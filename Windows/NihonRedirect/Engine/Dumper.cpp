#include "pch.h"
#include "Dumper.h"
#include "Options.h"
#include "Logger.h"
#include "Patchfinder.h"
#include <unordered_map>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>

namespace Nihon
{
    namespace Dumper
    {
        namespace
        {
            // Standard libcurl CURLoption constants (invariant across libcurl 7.x / 8.x).
            constexpr uint32_t OPT_NOBODY = 44;
            constexpr uint32_t OPT_UPLOAD = 46;
            constexpr uint32_t OPT_POST = 47;
            constexpr uint32_t OPT_POSTFIELDSIZE = 60;
            constexpr uint32_t OPT_HTTPGET = 80;

            constexpr uint32_t OPT_WRITEDATA = 10001;
            constexpr uint32_t OPT_URL = 10002;
            constexpr uint32_t OPT_READDATA = 10009;
            constexpr uint32_t OPT_POSTFIELDS = 10015;
            constexpr uint32_t OPT_HTTPHEADER = 10023;
            constexpr uint32_t OPT_HEADERDATA = 10029;
            constexpr uint32_t OPT_CUSTOMREQUEST = 10036;
            constexpr uint32_t OPT_COPYPOSTFIELDS = 10165;

            constexpr uint32_t OPT_WRITEFUNCTION = 20011;
            constexpr uint32_t OPT_READFUNCTION = 20012;
            constexpr uint32_t OPT_HEADERFUNCTION = 20079;

            constexpr uint32_t OPT_POSTFIELDSIZE_LARGE = 30120;

            constexpr size_t MaxBodyBytes = 4 * 1024 * 1024; // 4 MB cap per body
            constexpr ULONGLONG IdleFlushMs = 1500;

            using CurlIoFn = size_t(__cdecl*)(char* ptr, size_t size, size_t nmemb, void* userdata);

            struct CurlSlist
            {
                char* data;
                CurlSlist* next;
            };

            struct DumpRecord
            {
                uint32_t id = 0;
                std::string timestamp;
                std::string url;
                std::string method;
                std::vector<std::string> reqHeaders;
                std::vector<uint8_t> reqBody;
                bool reqBodyTruncated = false;

                std::string respStatus;
                std::vector<std::string> respHeaders;
                std::vector<uint8_t> respBody;
                bool respBodyTruncated = false;
            };

            struct Session
            {
                void* handle = nullptr;
                CurlIoFn origWriteFn = nullptr;
                CurlIoFn origHeaderFn = nullptr;
                CurlIoFn origReadFn = nullptr;
                void* writeData = nullptr;
                void* headerData = nullptr;
                void* readData = nullptr;

                const char* pendingPostFields = nullptr;
                int64_t pendingPostSize = -1;

                bool hasUrl = false;
                bool hasResponse = false;
                bool dirty = false;
                ULONGLONG lastActivityMs = 0;

                DumpRecord record;
            };

            CRITICAL_SECTION g_lock;
            bool g_initialized = false;
            volatile LONG g_stopping = 0;
            HANDLE g_flushThread = nullptr;
            std::wstring g_dumpDir;
            volatile LONG g_nextId = 0;

            std::unordered_map<void*, Session*> g_byHandle;
            std::unordered_map<void*, Session*> g_byWriteData;
            std::unordered_map<void*, Session*> g_byHeaderData;
            std::unordered_map<void*, Session*> g_byReadData;

            std::string CurrentTimeString()
            {
                SYSTEMTIME t;
                GetLocalTime(&t);
                char buf[32];
                snprintf(buf, sizeof(buf), "%02u:%02u:%02u.%03u", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
                return std::string(buf);
            }

            std::wstring MakeDumpDir(const char* gameTag)
            {
                std::wstring base = Options::Directory() + L"dumps\\";
                CreateDirectoryW(base.c_str(), nullptr);

                SYSTEMTIME t;
                GetLocalTime(&t);
                wchar_t sub[128];
                swprintf(sub, 128, L"%hs_%04u%02u%02u_%02u%02u%02u\\",
                         (gameTag && *gameTag) ? gameTag : "game",
                         t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);

                std::wstring full = base + sub;
                CreateDirectoryW(full.c_str(), nullptr);
                return full;
            }

            bool IsMostlyText(const std::vector<uint8_t>& data)
            {
                if (data.empty())
                    return true;
                size_t check = data.size() < 4096 ? data.size() : 4096;
                for (size_t i = 0; i < check; i++)
                {
                    uint8_t c = data[i];
                    if (c == 0)
                        return false;
                    if (c < 0x20 && c != '\r' && c != '\n' && c != '\t')
                        return false;
                }
                return true;
            }

            void AppendJsonEscaped(std::string& out, const char* data, size_t len)
            {
                out.push_back('"');
                for (size_t i = 0; i < len; i++)
                {
                    unsigned char c = (unsigned char)data[i];
                    switch (c)
                    {
                    case '"': out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if (c < 0x20)
                        {
                            char esc[8];
                            snprintf(esc, sizeof(esc), "\\u%04x", c);
                            out += esc;
                        }
                        else
                        {
                            out.push_back((char)c);
                        }
                        break;
                    }
                }
                out.push_back('"');
            }

            void AppendJsonEscaped(std::string& out, const std::string& s)
            {
                AppendJsonEscaped(out, s.data(), s.size());
            }

            std::wstring SanitizeFilenamePart(const std::string& url)
            {
                size_t scheme = url.find("://");
                size_t start = scheme == std::string::npos ? 0 : scheme + 3;
                size_t q = url.find_first_of("?#", start);
                std::string part = q == std::string::npos ? url.substr(start) : url.substr(start, q - start);

                std::wstring out;
                out.reserve(80);
                for (char c : part)
                {
                    if (out.size() >= 80)
                        break;
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')
                        out.push_back((wchar_t)(unsigned char)c);
                    else if (c == '/' || c == ':')
                        out.push_back(L'_');
                }
                while (!out.empty() && out.back() == L'_')
                    out.pop_back();
                if (out.empty())
                    out = L"request";
                return out;
            }

            void WriteBytesToFile(const std::wstring& path, const void* data, size_t size)
            {
                HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE)
                    return;

                const uint8_t* ptr = (const uint8_t*)data;
                size_t remaining = size;
                while (remaining > 0)
                {
                    DWORD chunk = remaining > (1u << 24) ? (1u << 24) : (DWORD)remaining;
                    DWORD written = 0;
                    if (!WriteFile(file, ptr, chunk, &written, nullptr) || written == 0)
                        break;
                    ptr += written;
                    remaining -= written;
                }
                CloseHandle(file);
            }

            void WriteRecordToDisk(const DumpRecord& rec)
            {
                if (g_dumpDir.empty() || rec.url.empty())
                    return;

                wchar_t prefix[32];
                swprintf(prefix, 32, L"%04u_", rec.id);
                std::wstring stem = std::wstring(prefix) + SanitizeFilenamePart(rec.url);
                std::wstring jsonPath = g_dumpDir + stem + L".json";

                std::string reqBinName;
                bool reqText = IsMostlyText(rec.reqBody);
                if (!rec.reqBody.empty() && !reqText)
                {
                    std::wstring binPath = g_dumpDir + stem + L"_req.bin";
                    WriteBytesToFile(binPath, rec.reqBody.data(), rec.reqBody.size());
                    int n = WideCharToMultiByte(CP_UTF8, 0, (stem + L"_req.bin").c_str(), -1, nullptr, 0, nullptr, nullptr);
                    if (n > 1)
                    {
                        reqBinName.resize((size_t)n - 1);
                        WideCharToMultiByte(CP_UTF8, 0, (stem + L"_req.bin").c_str(), -1, reqBinName.data(), n, nullptr, nullptr);
                    }
                }

                std::string respBinName;
                bool respText = IsMostlyText(rec.respBody);
                if (!rec.respBody.empty() && !respText)
                {
                    std::wstring binPath = g_dumpDir + stem + L"_resp.bin";
                    WriteBytesToFile(binPath, rec.respBody.data(), rec.respBody.size());
                    int n = WideCharToMultiByte(CP_UTF8, 0, (stem + L"_resp.bin").c_str(), -1, nullptr, 0, nullptr, nullptr);
                    if (n > 1)
                    {
                        respBinName.resize((size_t)n - 1);
                        WideCharToMultiByte(CP_UTF8, 0, (stem + L"_resp.bin").c_str(), -1, respBinName.data(), n, nullptr, nullptr);
                    }
                }

                std::string json;
                json.reserve(1024 + (reqText ? rec.reqBody.size() : 0) + (respText ? rec.respBody.size() : 0));

                char numBuf[64];
                json += "{\n  \"id\": ";
                snprintf(numBuf, sizeof(numBuf), "%u", rec.id);
                json += numBuf;

                json += ",\n  \"timestamp\": ";
                AppendJsonEscaped(json, rec.timestamp);

                json += ",\n  \"method\": ";
                AppendJsonEscaped(json, rec.method.empty() ? (rec.reqBody.empty() ? "GET" : "POST") : rec.method);

                json += ",\n  \"url\": ";
                AppendJsonEscaped(json, rec.url);

                // Client request
                json += ",\n  \"request\": {\n    \"headers\": [";
                for (size_t i = 0; i < rec.reqHeaders.size(); i++)
                {
                    if (i > 0) json += ", ";
                    json += "\n      ";
                    AppendJsonEscaped(json, rec.reqHeaders[i]);
                }
                if (!rec.reqHeaders.empty()) json += "\n    ";
                json += "],\n    \"bodySize\": ";
                snprintf(numBuf, sizeof(numBuf), "%zu", rec.reqBody.size());
                json += numBuf;
                if (rec.reqBodyTruncated)
                    json += ",\n    \"truncated\": true";
                if (!reqBinName.empty())
                {
                    json += ",\n    \"bodyFile\": ";
                    AppendJsonEscaped(json, reqBinName);
                }
                else
                {
                    json += ",\n    \"body\": ";
                    AppendJsonEscaped(json, (const char*)rec.reqBody.data(), rec.reqBody.size());
                }
                json += "\n  }";

                // Server response
                json += ",\n  \"response\": {\n    \"status\": ";
                AppendJsonEscaped(json, rec.respStatus);

                json += ",\n    \"headers\": [";
                for (size_t i = 0; i < rec.respHeaders.size(); i++)
                {
                    if (i > 0) json += ", ";
                    json += "\n      ";
                    AppendJsonEscaped(json, rec.respHeaders[i]);
                }
                if (!rec.respHeaders.empty()) json += "\n    ";
                json += "],\n    \"bodySize\": ";
                snprintf(numBuf, sizeof(numBuf), "%zu", rec.respBody.size());
                json += numBuf;
                if (rec.respBodyTruncated)
                    json += ",\n    \"truncated\": true";
                if (!respBinName.empty())
                {
                    json += ",\n    \"bodyFile\": ";
                    AppendJsonEscaped(json, respBinName);
                }
                else
                {
                    json += ",\n    \"body\": ";
                    AppendJsonEscaped(json, (const char*)rec.respBody.data(), rec.respBody.size());
                }
                json += "\n  }\n}\n";

                WriteBytesToFile(jsonPath, json.data(), json.size());

                Logger::Info("dumper", "#%04u %s %s (req %zuB, resp %zuB) -> %ls.json",
                             rec.id,
                             rec.method.empty() ? (rec.reqBody.empty() ? "GET" : "POST") : rec.method.c_str(),
                             rec.url.c_str(),
                             rec.reqBody.size(),
                             rec.respBody.size(),
                             stem.c_str());
            }

            // Must be called with g_lock held. Moves out the current record if it has content to dump.
            bool DetachRecordLocked(Session* s, DumpRecord& out)
            {
                if (!s->hasUrl || !s->dirty)
                    return false;

                out = std::move(s->record);
                if (out.id == 0)
                    out.id = (uint32_t)InterlockedIncrement(&g_nextId);

                s->record = DumpRecord{};
                s->hasUrl = false;
                s->hasResponse = false;
                s->dirty = false;
                s->pendingPostFields = nullptr;
                s->pendingPostSize = -1;
                return true;
            }

            Session* GetOrCreateSessionLocked(void* handle)
            {
                auto it = g_byHandle.find(handle);
                if (it != g_byHandle.end())
                    return it->second;

                auto* s = new Session();
                s->handle = handle;
                s->lastActivityMs = GetTickCount64();
                g_byHandle[handle] = s;
                return s;
            }

            void AppendBody(std::vector<uint8_t>& dst, bool& truncated, const void* src, size_t len)
            {
                if (!src || len == 0)
                    return;
                if (dst.size() >= MaxBodyBytes)
                {
                    truncated = true;
                    return;
                }
                size_t allow = MaxBodyBytes - dst.size();
                if (len > allow)
                {
                    len = allow;
                    truncated = true;
                }
                const uint8_t* p = (const uint8_t*)src;
                dst.insert(dst.end(), p, p + len);
            }

            size_t __cdecl WriteProxy(char* ptr, size_t size, size_t nmemb, void* userdata)
            {
                CurlIoFn orig = nullptr;
                const size_t total = size * nmemb;

                if (g_initialized && userdata)
                {
                    EnterCriticalSection(&g_lock);
                    auto it = g_byWriteData.find(userdata);
                    if (it != g_byWriteData.end())
                    {
                        Session* s = it->second;
                        orig = s->origWriteFn;
                        if (ptr && total > 0 && s->hasUrl)
                        {
                            AppendBody(s->record.respBody, s->record.respBodyTruncated, ptr, total);
                            s->hasResponse = true;
                            s->dirty = true;
                            s->lastActivityMs = GetTickCount64();
                        }
                    }
                    LeaveCriticalSection(&g_lock);
                }

                return orig ? orig(ptr, size, nmemb, userdata) : total;
            }

            size_t __cdecl HeaderProxy(char* buffer, size_t size, size_t nitems, void* userdata)
            {
                CurlIoFn orig = nullptr;
                const size_t total = size * nitems;

                if (g_initialized && userdata)
                {
                    EnterCriticalSection(&g_lock);
                    auto it = g_byHeaderData.find(userdata);
                    if (it != g_byHeaderData.end())
                    {
                        Session* s = it->second;
                        orig = s->origHeaderFn;
                        if (buffer && total > 0 && s->hasUrl)
                        {
                            size_t len = total;
                            while (len > 0 && (buffer[len - 1] == '\r' || buffer[len - 1] == '\n'))
                                len--;
                            if (len > 0)
                            {
                                std::string line(buffer, len);
                                if (line.size() >= 5 && _strnicmp(line.c_str(), "HTTP/", 5) == 0)
                                    s->record.respStatus = std::move(line);
                                else if (s->record.respHeaders.size() < 128)
                                    s->record.respHeaders.push_back(std::move(line));
                                s->hasResponse = true;
                                s->dirty = true;
                                s->lastActivityMs = GetTickCount64();
                            }
                        }
                    }
                    LeaveCriticalSection(&g_lock);
                }

                return orig ? orig(buffer, size, nitems, userdata) : total;
            }

            size_t __cdecl ReadProxy(char* buffer, size_t size, size_t nitems, void* userdata)
            {
                CurlIoFn orig = nullptr;

                if (g_initialized && userdata)
                {
                    EnterCriticalSection(&g_lock);
                    auto it = g_byReadData.find(userdata);
                    if (it != g_byReadData.end())
                        orig = it->second->origReadFn;
                    LeaveCriticalSection(&g_lock);
                }

                if (!orig)
                    return 0;

                size_t got = orig(buffer, size, nitems, userdata);

                // CURL_READFUNC_ABORT (0x10000000) and CURL_READFUNC_PAUSE (0x10000001) are sentinel codes, not byte counts.
                if (g_initialized && userdata && buffer && got > 0 && got <= size * nitems)
                {
                    EnterCriticalSection(&g_lock);
                    auto it = g_byReadData.find(userdata);
                    if (it != g_byReadData.end())
                    {
                        Session* s = it->second;
                        if (s->hasUrl)
                        {
                            AppendBody(s->record.reqBody, s->record.reqBodyTruncated, buffer, got);
                            s->dirty = true;
                            s->lastActivityMs = GetTickCount64();
                        }
                    }
                    LeaveCriticalSection(&g_lock);
                }

                return got;
            }

            void CopyPendingPostFields(Session* s)
            {
                if (!s->pendingPostFields || !PE::IsReadable(s->pendingPostFields, 1))
                    return;

                size_t len = 0;
                if (s->pendingPostSize >= 0)
                {
                    len = (size_t)s->pendingPostSize;
                    if (len > MaxBodyBytes)
                        len = MaxBodyBytes;
                }
                else
                {
                    len = strnlen(s->pendingPostFields, 65536);
                }

                if (len > 0 && PE::IsReadable(s->pendingPostFields, len))
                {
                    s->record.reqBody.clear();
                    s->record.reqBodyTruncated = false;
                    AppendBody(s->record.reqBody, s->record.reqBodyTruncated, s->pendingPostFields, len);
                    s->dirty = true;
                }
            }

            DWORD WINAPI FlushThreadProc(LPVOID)
            {
                while (!g_stopping)
                {
                    Sleep(500);
                    if (g_stopping)
                        break;

                    std::vector<DumpRecord> ready;
                    const ULONGLONG now = GetTickCount64();

                    EnterCriticalSection(&g_lock);
                    for (auto& kv : g_byHandle)
                    {
                        Session* s = kv.second;
                        if (s->hasUrl && s->hasResponse && s->dirty && now - s->lastActivityMs >= IdleFlushMs)
                        {
                            DumpRecord rec;
                            if (DetachRecordLocked(s, rec))
                                ready.push_back(std::move(rec));
                        }
                    }
                    LeaveCriticalSection(&g_lock);

                    for (const auto& rec : ready)
                        WriteRecordToDisk(rec);
                }
                return 0;
            }
        }

        void Init(const char* gameTag)
        {
            if (g_initialized)
                return;

            InitializeCriticalSection(&g_lock);
            g_dumpDir = MakeDumpDir(gameTag);
            g_stopping = 0;
            g_initialized = true;

            g_flushThread = CreateThread(nullptr, 0, FlushThreadProc, nullptr, 0, nullptr);
            Logger::Info("dumper", "dumper active, saving client requests and server responses to %ls", g_dumpDir.c_str());
        }

        void Shutdown()
        {
            if (!g_initialized)
                return;

            InterlockedExchange(&g_stopping, 1);
            if (g_flushThread)
            {
                WaitForSingleObject(g_flushThread, 2000);
                CloseHandle(g_flushThread);
                g_flushThread = nullptr;
            }

            std::vector<DumpRecord> remaining;
            EnterCriticalSection(&g_lock);
            for (auto& kv : g_byHandle)
            {
                DumpRecord rec;
                if (DetachRecordLocked(kv.second, rec))
                    remaining.push_back(std::move(rec));
            }
            LeaveCriticalSection(&g_lock);

            for (const auto& rec : remaining)
                WriteRecordToDisk(rec);
        }

        void* OnCurlSetopt(void* handle, uint32_t option, void* value)
        {
            if (!g_initialized || !handle)
                return value;

            DumpRecord flushed;
            bool shouldFlush = false;
            void* ret = value;

            EnterCriticalSection(&g_lock);
            Session* s = GetOrCreateSessionLocked(handle);
            s->lastActivityMs = GetTickCount64();

            switch (option)
            {
            case OPT_URL:
            {
                if (value && PE::IsReadable(value, 1))
                {
                    if (s->hasUrl && s->dirty)
                        shouldFlush = DetachRecordLocked(s, flushed);

                    const char* urlStr = (const char*)value;
                    size_t len = strnlen(urlStr, 4096);
                    s->record.id = (uint32_t)InterlockedIncrement(&g_nextId);
                    s->record.timestamp = CurrentTimeString();
                    s->record.url.assign(urlStr, len);
                    s->hasUrl = true;
                    s->dirty = true;
                }
                break;
            }

            case OPT_CUSTOMREQUEST:
                if (value && PE::IsReadable(value, 1))
                    s->record.method.assign((const char*)value, strnlen((const char*)value, 32));
                break;

            case OPT_POST:
                if ((uintptr_t)value != 0 && s->record.method.empty())
                    s->record.method = "POST";
                break;

            case OPT_HTTPGET:
                if ((uintptr_t)value != 0 && s->record.method.empty())
                    s->record.method = "GET";
                break;

            case OPT_UPLOAD:
                if ((uintptr_t)value != 0 && s->record.method.empty())
                    s->record.method = "PUT";
                break;

            case OPT_NOBODY:
                if ((uintptr_t)value != 0 && s->record.method.empty())
                    s->record.method = "HEAD";
                break;

            case OPT_HTTPHEADER:
            {
                s->record.reqHeaders.clear();
                auto* node = (const CurlSlist*)value;
                for (int i = 0; i < 128 && node && PE::IsReadable(node, sizeof(CurlSlist)); i++)
                {
                    if (node->data && PE::IsReadable(node->data, 1))
                        s->record.reqHeaders.emplace_back(node->data, strnlen(node->data, 2048));
                    node = node->next;
                }
                break;
            }

            case OPT_POSTFIELDS:
            case OPT_COPYPOSTFIELDS:
                s->pendingPostFields = (const char*)value;
                if (s->record.method.empty() && value)
                    s->record.method = "POST";
                CopyPendingPostFields(s);
                break;

            case OPT_POSTFIELDSIZE:
            case OPT_POSTFIELDSIZE_LARGE:
                s->pendingPostSize = (int64_t)(intptr_t)value;
                if (s->pendingPostFields)
                    CopyPendingPostFields(s);
                break;

            case OPT_WRITEFUNCTION:
                s->origWriteFn = (CurlIoFn)value;
                if (value)
                    ret = (void*)&WriteProxy;
                break;

            case OPT_WRITEDATA:
                if (s->writeData)
                    g_byWriteData.erase(s->writeData);
                s->writeData = value;
                if (value)
                    g_byWriteData[value] = s;
                break;

            case OPT_HEADERFUNCTION:
                s->origHeaderFn = (CurlIoFn)value;
                if (value)
                    ret = (void*)&HeaderProxy;
                break;

            case OPT_HEADERDATA:
                if (s->headerData)
                    g_byHeaderData.erase(s->headerData);
                s->headerData = value;
                if (value)
                    g_byHeaderData[value] = s;
                break;

            case OPT_READFUNCTION:
                s->origReadFn = (CurlIoFn)value;
                if (value)
                    ret = (void*)&ReadProxy;
                break;

            case OPT_READDATA:
                if (s->readData)
                    g_byReadData.erase(s->readData);
                s->readData = value;
                if (value)
                    g_byReadData[value] = s;
                break;

            default:
                break;
            }

            LeaveCriticalSection(&g_lock);

            if (shouldFlush)
                WriteRecordToDisk(flushed);

            return ret;
        }
    }
}

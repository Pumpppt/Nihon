#include "Unreal.h"
#include "Logger.h"
#include "Options.h"
#include "Redirection.h"
#include "Stage.h"
#include "../FortniteGame/Hooks.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace Nihon
{
    namespace Unreal
    {
        std::string FString::ToUtf8(const FString* str)
        {
            if (!str || !str->Data || str->Length <= 0 || str->Length > 16384)
                return {};
            if (!Elf::IsReadable(str->Data, (size_t)str->Length * sizeof(char16_t)))
                return {};

            std::string out;
            out.reserve((size_t)str->Length * 2);

            int32_t count = str->Length;
            // Ignore trailing null terminator if present in Length
            if (count > 0 && str->Data[count - 1] == 0)
                count--;

            for (int32_t i = 0; i < count; i++)
            {
                char16_t c = str->Data[i];
                if (c == 0)
                    break;
                if (c <= 0x7F)
                {
                    out.push_back((char)c);
                }
                else if (c <= 0x7FF)
                {
                    out.push_back((char)(0xC0 | (c >> 6)));
                    out.push_back((char)(0x80 | (c & 0x3F)));
                }
                else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < count)
                {
                    char16_t c2 = str->Data[i + 1];
                    if (c2 >= 0xDC00 && c2 <= 0xDFFF)
                    {
                        uint32_t cp = 0x10000 + (((uint32_t)(c - 0xD800) << 10) | (uint32_t)(c2 - 0xDC00));
                        out.push_back((char)(0xF0 | (cp >> 18)));
                        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back((char)(0x80 | (cp & 0x3F)));
                        i++;
                        continue;
                    }
                    out.push_back('?');
                }
                else
                {
                    out.push_back((char)(0xE0 | (c >> 12)));
                    out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (c & 0x3F)));
                }
            }
            return out;
        }

        FString FString::FromUtf8Heap(const char* utf8)
        {
            FString fs{};
            if (!utf8 || !*utf8)
                return fs;

            int32_t utf16len = 0;
            const unsigned char* s = (const unsigned char*)utf8;
            while (*s)
            {
                if ((*s & 0x80) == 0) { s += 1; utf16len += 1; }
                else if ((*s & 0xE0) == 0xC0) { s += 2; utf16len += 1; }
                else if ((*s & 0xF0) == 0xE0) { s += 3; utf16len += 1; }
                else { s += 4; utf16len += 1; }
            }

            fs.Length = fs.MaxSize = utf16len + 1;
            fs.Data = (char16_t*)malloc((size_t)fs.MaxSize * sizeof(char16_t));
            if (!fs.Data)
            {
                fs.Length = fs.MaxSize = 0;
                return fs;
            }

            int32_t i = 0;
            s = (const unsigned char*)utf8;
            while (*s && i < utf16len)
            {
                if ((*s & 0x80) == 0)
                {
                    fs.Data[i++] = *s++;
                }
                else if ((*s & 0xE0) == 0xC0 && s[1])
                {
                    fs.Data[i++] = (char16_t)(((s[0] & 0x1F) << 6) | (s[1] & 0x3F));
                    s += 2;
                }
                else if ((*s & 0xF0) == 0xE0 && s[1] && s[2])
                {
                    fs.Data[i++] = (char16_t)(((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F));
                    s += 3;
                }
                else
                {
                    fs.Data[i++] = u'?';
                    for (int k = 0; k < 4 && *s; k++) s++;
                }
            }
            fs.Data[i] = 0;
            return fs;
        }

        void FString::FreeHeap(FString* str)
        {
            if (!str)
                return;
            if (str->Data)
                free(str->Data);
            str->Data = nullptr;
            str->Length = 0;
            str->MaxSize = 0;
        }

        namespace
        {
            constexpr int MaxFaults = 5;
            constexpr int MaxVerifiedChecks = 3;
            constexpr int32_t MaxUrlChars = 16384;

            std::atomic<int> g_faults[2]{};
            std::atomic<int> g_disabled[2]{};
            std::atomic<int> g_verified[2]{};

            bool StartsWithHttp16(const char16_t* s, int32_t len)
            {
                if (!s || len < 8)
                    return false;
                auto eq = [](char16_t a, char b) -> bool
                {
                    if (a >= u'A' && a <= u'Z') a = (char16_t)(a + 32);
                    return a == (char16_t)(unsigned char)b;
                };
                if (eq(s[0], 'h') && eq(s[1], 't') && eq(s[2], 't') && eq(s[3], 'p'))
                {
                    if (s[4] == u':' && s[5] == u'/' && s[6] == u'/')
                        return true;
                    if (eq(s[4], 's') && s[5] == u':' && s[6] == u'/' && s[7] == u'/')
                        return true;
                }
                return false;
            }

            uint32_t DiscoverUrlOffsetRuntime(const void* req)
            {
                if (!req || !Elf::IsReadable(req, 0x400))
                    return 0;

                const uintptr_t base = (uintptr_t)req;
                for (uint32_t off = 0x10; off <= 0x3E0; off += 8)
                {
                    const FString* cand = (const FString*)(base + off);
                    if (cand->Length >= 8 && cand->Length <= MaxUrlChars &&
                        cand->MaxSize >= cand->Length && cand->MaxSize <= 65536 &&
                        cand->Data != nullptr &&
                        Elf::IsReadable(cand->Data, (size_t)cand->Length * sizeof(char16_t)))
                    {
                        if (cand->Data[cand->Length - 1] == 0 && StartsWithHttp16(cand->Data, cand->Length))
                            return off;
                    }
                }
                return 0;
            }

            void ScanVTableForMethods(int slot, void** vtable, bool isEos)
            {
                if (!vtable || !Elf::IsReadable(vtable, sizeof(void*) * 8))
                    return;

                uint32_t urlOffset = FCurlHttpRequest::UrlOffset[slot];

                // 1. Find GetURL & urlOffset statically from vtable slots
                if (urlOffset == 0)
                {
                    for (int64_t i = 0; i < 48; i++)
                    {
                        if (!Elf::IsReadable(&vtable[i], sizeof(void*)) || !Elf::IsExecutable((uintptr_t)vtable[i]))
                            break;
                        if (Patchfinder::FindThisOffsetInGetter((uint64_t)vtable[i], urlOffset))
                        {
                            FCurlHttpRequest::UrlOffset[slot] = urlOffset;
                            FCurlHttpRequest::GetUrlSlot[slot] = i;
                            Logger::Info("unreal", "%s geturl vtable slot %lld -> url offset 0x%x",
                                         isEos ? "eos" : "game", (long long)i, urlOffset);
                            break;
                        }
                    }
                }

                // 2. Find SetURL candidates in vtable slots using urlOffset
                if (urlOffset != 0 && FCurlHttpRequest::SetURLCandidateCount[slot] == 0)
                {
                    int count = 0;
                    for (int64_t i = 0; i < 48 && count < FCurlHttpRequest::MaxSetURLCandidates; i++)
                    {
                        if (i == FCurlHttpRequest::GetUrlSlot[slot])
                            continue;
                        if (!Elf::IsReadable(&vtable[i], sizeof(void*)) || !Elf::IsExecutable((uintptr_t)vtable[i]))
                            break;
                        if (Patchfinder::AddsOffsetToThis((uint64_t)vtable[i], urlOffset))
                            FCurlHttpRequest::SetURLCandidates[slot][count++] = i;
                    }

                    if (count > 0)
                    {
                        FCurlHttpRequest::SetURLCandidateCount[slot] = count;
                        FCurlHttpRequest::SetURLCandidatePos[slot] = 0;
                        Logger::Info("unreal", "%s seturl candidate vtable slot %lld (total %d, url offset 0x%x)",
                                     isEos ? "eos" : "game", (long long)FCurlHttpRequest::SetURLCandidates[slot][0], count, urlOffset);
                    }
                }
            }
        }

        void FCurlHttpRequest::PreInitializeFromVTable(bool isEos, void** vtable)
        {
            const int slot = isEos ? 1 : 0;
            ScanVTableForMethods(slot, vtable, isEos);
        }

        void FCurlHttpRequest::InitializeURLIndex(bool isEos)
        {
            const int slot = isEos ? 1 : 0;
            SetStage("redirect:find seturl");

            if (VTable)
                ScanVTableForMethods(slot, VTable, isEos);

            // Verify static UrlOffset actually points to a live URL string; otherwise discover on live object
            if (UrlOffset[slot] != 0)
            {
                std::string probe;
                if (!ReadCurrentUrl(isEos, probe) ||
                    (strncasecmp(probe.c_str(), "http://", 7) != 0 && strncasecmp(probe.c_str(), "https://", 8) != 0))
                {
                    uint32_t liveOff = DiscoverUrlOffsetRuntime(this);
                    if (liveOff != 0 && liveOff != UrlOffset[slot])
                    {
                        Logger::Warn("unreal", "%s static url offset 0x%x did not hold http url, switching to runtime offset 0x%x",
                                     isEos ? "eos" : "game", UrlOffset[slot], liveOff);
                        UrlOffset[slot] = liveOff;
                        SetURLCandidateCount[slot] = 0;
                        if (VTable)
                            ScanVTableForMethods(slot, VTable, isEos);
                    }
                }
            }

            // Runtime fallback: scan the live FCurlHttpRequest object for the FString URL field
            if (UrlOffset[slot] == 0)
            {
                uint32_t foundOff = DiscoverUrlOffsetRuntime(this);
                if (foundOff != 0)
                {
                    UrlOffset[slot] = foundOff;
                    Logger::Info("unreal", "%s discovered url offset 0x%x at runtime",
                                 isEos ? "eos" : "game", foundOff);
                    if (VTable)
                        ScanVTableForMethods(slot, VTable, isEos);
                }
            }

            if (SetURLCandidateCount[slot] == 0)
            {
                // Fallback to common UE IHttpRequest::SetURL slot 10 (and neighbors 11, 9, 3)
                SetURLCandidates[slot][0] = 10;
                SetURLCandidates[slot][1] = 3;
                SetURLCandidates[slot][2] = 11;
                SetURLCandidates[slot][3] = 9;
                SetURLCandidateCount[slot] = 4;
                SetURLCandidatePos[slot] = 0;
                Logger::Warn("unreal", "%s seturl not found by offset, probing vtable slots 10/3/11/9",
                             isEos ? "eos" : "game");
            }
        }

        bool FCurlHttpRequest::ReadCurrentUrl(bool isEos, std::string& outUtf8)
        {
            const int slot = isEos ? 1 : 0;
            uint32_t off = UrlOffset[slot];
            if (off == 0)
                return false;

            const FString* fs = (const FString*)((uintptr_t)this + off);
            if (!Elf::IsReadable(fs, sizeof(FString)))
                return false;

            outUtf8 = FString::ToUtf8(fs);
            return !outUtf8.empty();
        }

        bool FCurlHttpRequest::CallSetURL(const FString& url, int64_t index)
        {
            if (!VTable || index < 0 || index >= 0x80)
                return false;
            if (!Elf::IsReadable(&VTable[index], sizeof(void*)) || !Elf::IsExecutable((uintptr_t)VTable[index]))
                return false;

            ((void (*)(FCurlHttpRequest*, const FString*))VTable[index])(this, &url);
            return true;
        }

        bool FCurlHttpRequest::RedirectRequest(bool isEos)
        {
            const int slot = isEos ? 1 : 0;
            if (g_disabled[slot].load() != 0)
                return false;

            if (UrlOffset[slot] == 0 || SetURLCandidateCount[slot] == 0)
                InitializeURLIndex(isEos);

            SetStage("redirect:geturl");
            std::string currentUrl;
            if (!ReadCurrentUrl(isEos, currentUrl))
                return false;

            Redirection::UrlView parts;
            if (!Redirection::SplitUrl(currentUrl, parts) ||
                !Redirection::ShouldRedirect(parts.host, parts.path))
            {
                Logger::UrlFound(isEos ? "pr:eos" : "pr:game", currentUrl.c_str(), false, nullptr);
                return false;
            }

            const std::string& base = Redirection::BackendBase();
            if (base.empty())
                return false;

            const bool needsSlash = parts.tail.empty() || parts.tail[0] != '/';
            std::string rebuiltUtf8;
            rebuiltUtf8.reserve(base.size() + 1 + parts.tail.size());
            rebuiltUtf8.append(base);
            if (needsSlash)
                rebuiltUtf8.push_back('/');
            rebuiltUtf8.append(parts.tail);

            FString rebuilt = FString::FromUtf8Heap(rebuiltUtf8.c_str());
            if (!rebuilt.Data)
                return false;

            Logger::UrlFound(isEos ? "pr:eos" : "pr:game", currentUrl.c_str(), true, rebuiltUtf8.c_str());

            const bool verifying = g_verified[slot].load() < MaxVerifiedChecks;
            bool applied = false;

            const int count = SetURLCandidateCount[slot];
            for (int attempt = 0; attempt < count && !applied; attempt++)
            {
                int pos = (SetURLCandidatePos[slot] + attempt) % count;
                int64_t index = SetURLCandidates[slot][pos];

                SetStage("redirect:seturl");
                if (!CallSetURL(rebuilt, index))
                    continue;

                if (!verifying)
                {
                    applied = true;
                    break;
                }

                SetStage("redirect:verify");
                std::string checkUrl;
                bool matches = ReadCurrentUrl(isEos, checkUrl) &&
                               checkUrl.size() >= base.size() &&
                               strncasecmp(checkUrl.c_str(), base.c_str(), base.size()) == 0;

                if (matches)
                {
                    SetURLCandidatePos[slot] = pos;
                    applied = true;
                    if (++g_verified[slot] == 1)
                    {
                        Logger::Info("hooks", "%s redirect verified through vtable slot %lld",
                                     isEos ? "eos" : "game", (long long)index);
                        Hooks::NotifyRedirectVerified(isEos);
                    }
                }
                else
                {
                    Logger::Warn("unreal", "%s vtable slot %lld did not take new url, trying next candidate",
                                 isEos ? "eos" : "game", (long long)index);
                }
            }

            FString::FreeHeap(&rebuilt);

            if (!applied && verifying)
            {
                if (++g_faults[slot] >= MaxFaults && g_disabled[slot].exchange(1) == 0)
                    Logger::Error("hooks", "%s vtable redirect disabled: no candidate SetURL slot succeeded",
                                  isEos ? "eos" : "game");
                return false;
            }

            SetStage("redirect:done");
            return applied;
        }
    }
}

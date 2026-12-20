#include "Unreal.h"
#include "Logger.h"
#include "Options.h"
#include "Redirection.h"
#include "Stage.h"
#include "../FortniteGame/Hooks.h"

namespace Nihon
{
    namespace Unreal
    {
        FString::FString()
        {
            String = nullptr;
            Length = MaxSize = 0;
        }

        FString::FString(const char* other)
        {
            if (other)
            {
                MaxSize = Length = (uint32_t)strlen(other) + 1;
                AllocString();
                size_t converted = 0;
                mbstowcs_s(&converted, String, Length, other, _TRUNCATE);
            }
            else
            {
                String = nullptr;
                Length = MaxSize = 0;
            }
        }

        FString::FString(wchar_t* other)
        {
            if (other)
            {
                MaxSize = Length = (uint32_t)wcslen(other) + 1;
                AllocString();
                memcpy(String, other, Length * sizeof(wchar_t));
            }
            else
            {
                String = nullptr;
                Length = MaxSize = 0;
            }
        }

        FString::FString(uint32_t length)
        {
            MaxSize = Length = length + 1;
            AllocString();
        }

        __declspec(noinline) FString FString::operator+(FString other)
        {
            if (!String || !other.String)
                return *this;

            size_t selfLength = Length - 1;
            size_t otherLength = other.Length - 1;
            FString result((uint32_t)(selfLength + otherLength));

            memcpy(result.String, String, selfLength * sizeof(wchar_t));
            memcpy(result.String + selfLength, other.String, otherLength * sizeof(wchar_t));
            result.String[result.Length - 1] = 0;

            return result;
        }

        __declspec(noinline) void FString::operator+=(FString other)
        {
            if (!String || !other.String)
                return;

            size_t selfLength = Length - 1;
            size_t otherLength = other.Length - 1;
            Length = (uint32_t)(selfLength + otherLength + 1);
            wchar_t* old = String;

            AllocString();
            memcpy(String, old, selfLength * sizeof(wchar_t));
            memcpy(String + selfLength, other.String, otherLength * sizeof(wchar_t));
            String[Length - 1] = 0;
            free(old);
        }

        __declspec(noinline) FString FString::substr(size_t offset, size_t count)
        {
            if (count == npos)
                count = Length - offset - 1;
            else if (count > Length)
                return *this;

            FString result((uint32_t)count);
            memcpy(result.String, String + offset, count * sizeof(wchar_t));
            result.String[count] = 0;

            return result;
        }

        size_t FString::find(wchar_t c)
        {
            for (uint32_t i = 0; i < Length; i++)
                if (String[i] == c)
                    return i;
            return npos;
        }

        size_t FString::find(const wchar_t* needle)
        {
            size_t needleLength = wcslen(needle);
            for (uint32_t i = 0; i < Length; i++)
            {
                bool match = true;
                for (size_t x = 0; x < needleLength; x++)
                {
                    if (String[i + x] != needle[x])
                    {
                        match = false;
                        break;
                    }
                }
                if (match)
                    return i;
            }
            return npos;
        }

        bool FString::starts_with(const wchar_t* needle)
        {
            size_t needleLength = wcslen(needle);
            for (size_t i = 0; i < needleLength; i++)
                if (String[i] != needle[i])
                    return false;
            return true;
        }

        bool FString::ends_with(const wchar_t* needle)
        {
            size_t needleLength = wcslen(needle);
            size_t start = (size_t)Length - 1 - needleLength;
            for (size_t i = 0; i < needleLength; i++)
                if (String[start + i] != needle[i])
                    return false;
            return true;
        }

        size_t FString::find_first_of(wchar_t c)
        {
            return find(c);
        }

        wchar_t* FString::c_str()
        {
            return String;
        }

        FString::operator wchar_t*()
        {
            return String;
        }

        void FString::Dealloc()
        {
            // GetURL() strings belong to the engine allocator. Without its Realloc the string is leaked (a few
            // hundred bytes per request) instead of calling through a null pointer.
            if (String && FMemory__Realloc)
                FMemory::Free(String);
            String = nullptr;
            Length = MaxSize = 0;
        }

        void FString::AllocString()
        {
            String = FMemory__Realloc ? FMemory::MallocForType<wchar_t>(Length) : nullptr;
        }

        namespace
        {
            constexpr LONG MaxFaults = 5;
            constexpr LONG MaxVerifiedChecks = 3;
            constexpr size_t MaxUrlChars = 16384;

            volatile LONG g_faults[2] = {};
            volatile LONG g_disabled[2] = {};
            volatile LONG g_verified[2] = {};

            // The redirected url lives in our own heap block: SetURL copies it, and this keeps the redirect
            // independent of whether the engine allocator was found.
            wchar_t* HeapWide(size_t chars)
            {
                return (wchar_t*)HeapAlloc(GetProcessHeap(), 0, chars * sizeof(wchar_t));
            }

            LONG OnFault(EXCEPTION_POINTERS* info, int slot)
            {
                LONG faults = InterlockedIncrement(&g_faults[slot]);
                auto record = info->ExceptionRecord;

                HMODULE module = nullptr;
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)record->ExceptionAddress, &module);

                Logger::Error("hooks", "%s redirect fault %ld/%ld in '%s': code 0x%08lx at 0x%llx (module 0x%llx+0x%llx)",
                              slot ? "eos" : "game", faults, MaxFaults, Stage, record->ExceptionCode,
                              (unsigned long long)record->ExceptionAddress, (unsigned long long)module,
                              (unsigned long long)((uint64_t)record->ExceptionAddress - (uint64_t)module));

                if (faults >= MaxFaults && InterlockedExchange(&g_disabled[slot], 1) == 0)
                    Logger::Error("hooks", "%s vtable redirect disabled after repeated faults", slot ? "eos" : "game");

                return EXCEPTION_EXECUTE_HANDLER;
            }

            void FreeEngineString(FString& value)
            {
                value.Dealloc();
            }
        }

        FString FCurlHttpRequest::GetURL()
        {
            FString result;
            if (!VTable || !PE::IsReadable(VTable, sizeof(void*)) || !PE::IsExecutable((uint64_t)VTable[0]))
                return result;

            // FString GetURL() const: `this` in rcx, hidden return buffer in rdx.
            ((void (*)(FCurlHttpRequest*, FString*))VTable[0])(this, &result);
            return result;
        }

        void FCurlHttpRequest::InitializeURLIndex(bool isEos)
        {
            const int slot = isEos ? 1 : 0;
            int count = 0;
            uint32_t urlOffset = 0;

            SetStage("redirect:find seturl");

            // Getter loads `lea rdx, [this+off]`, so the setter is whatever else adds that same offset to `this`.
            if (VTable && PE::IsReadable(VTable, sizeof(void*) * 0x20) &&
                Patchfinder::FindThisOffsetInGetter((uint64_t)VTable[0], urlOffset))
            {
                for (int64_t i = 1; i < 0x20 && count < MaxSetURLCandidates; i++)
                {
                    if (!PE::IsExecutable((uint64_t)VTable[i]))
                        continue;

                    if (Patchfinder::AddsOffsetToThis((uint64_t)VTable[i], urlOffset))
                        SetURLCandidates[slot][count++] = i;
                }
            }

            // Same default as the reference lib when the getter can't be decoded.
            if (count == 0)
            {
                SetURLCandidates[slot][count++] = 10;
                Logger::Warn("hooks", "%s seturl not found by offset, assuming vtable slot 10", isEos ? "eos" : "game");
            }
            else
            {
                Logger::Info("hooks", "%s seturl candidate vtable slot %lld (url offset 0x%x)", isEos ? "eos" : "game",
                             (long long)SetURLCandidates[slot][0], urlOffset);
            }

            SetURLCandidatePos[slot] = 0;
            SetURLCandidateCount[slot] = count;
        }

        bool FCurlHttpRequest::CallSetURL(FString& url, int64_t index)
        {
            if (index < 0 || index >= 0x80 || !PE::IsReadable(&VTable[index], sizeof(void*)) ||
                !PE::IsExecutable((uint64_t)VTable[index]))
                return false;

            // void SetURL(const FString&): a reference is a pointer to the string.
            ((void (*)(FCurlHttpRequest*, FString*))VTable[index])(this, &url);
            return true;
        }

        void FCurlHttpRequest::RedirectRequestImpl(bool isEos)
        {
            const int slot = isEos ? 1 : 0;
            if (g_disabled[slot])
                return;

            if (SetURLCandidateCount[slot] == 0)
                InitializeURLIndex(isEos);

            SetStage("redirect:geturl");
            FString url = GetURL();
            if (!url.String || url.Length < 2 || url.Length > MaxUrlChars)
            {
                FreeEngineString(url);
                return;
            }

            Redirection::UrlView parts;
            if (!Redirection::SplitUrl(std::wstring_view(url.String, url.Length - 1), parts) ||
                !Redirection::ShouldRedirect(parts.host, parts.path))
            {
                Logger::UrlFound(L"fortnite", url.String, false, nullptr);
                FreeEngineString(url);
                return;
            }

            // backend base + the original path/query. A bare host or a query without a path gets a '/'.
            const std::wstring& base = Redirection::BackendBase();
            const bool needsSlash = parts.tail.empty() || parts.tail[0] != L'/';
            const size_t length = base.size() + (needsSlash ? 1 : 0) + parts.tail.size();

            wchar_t* buffer = length && length < MaxUrlChars ? HeapWide(length + 1) : nullptr;
            if (!buffer)
            {
                FreeEngineString(url);
                return;
            }

            wmemcpy(buffer, base.data(), base.size());
            size_t cursor = base.size();
            if (needsSlash)
                buffer[cursor++] = L'/';
            wmemcpy(buffer + cursor, parts.tail.data(), parts.tail.size());
            buffer[length] = 0;

            FString rebuilt;
            rebuilt.String = buffer;
            rebuilt.Length = rebuilt.MaxSize = (uint32_t)length + 1;

            Logger::UrlFound(L"fortnite", url.String, true, buffer);

            const bool verifying = g_verified[slot] < MaxVerifiedChecks;
            bool applied = false;

            // Try the best candidate first. Until a request has been read back correctly, every redirect is
            // verified, so a wrong slot is detected on the very first request instead of being trusted blindly.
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
                FString check = GetURL();
                // The slot took the url if the engine now reports the backend. Prefix only: SetURL may normalise the rest.
                bool matches = check.String && check.Length > base.size() &&
                               _wcsnicmp(check.String, base.c_str(), base.size()) == 0;
                FreeEngineString(check);

                if (matches)
                {
                    SetURLCandidatePos[slot] = pos;
                    applied = true;

                    if (InterlockedIncrement(&g_verified[slot]) == 1)
                    {
                        Logger::Info("hooks", "%s redirect verified through vtable slot %lld", isEos ? "eos" : "game",
                                     (long long)index);
                        Hooks::NotifyRedirectVerified(isEos);
                    }
                }
                else
                {
                    Logger::Warn("hooks", "%s vtable slot %lld did not take the new url, trying next candidate",
                                 isEos ? "eos" : "game", (long long)index);
                }
            }

            if (!applied && verifying && InterlockedExchange(&g_disabled[slot], 1) == 0)
                Logger::Error("hooks", "%s vtable redirect disabled: no vtable slot accepted the new url", isEos ? "eos" : "game");

            HeapFree(GetProcessHeap(), 0, buffer);
            FreeEngineString(url);
            SetStage("redirect:done");
        }

        bool FCurlHttpRequest::RedirectRequest(bool isEos)
        {
            __try
            {
                RedirectRequestImpl(isEos);
                return true;
            }
            __except (OnFault(GetExceptionInformation(), isEos ? 1 : 0))
            {
                return false;
            }
        }
    }
}

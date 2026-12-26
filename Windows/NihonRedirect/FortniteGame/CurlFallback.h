#pragma once
#include "../Engine/pch.h"
#include "../Engine/Options.h"
#include "../Engine/Redirection.h"
#include "../Engine/Dumper.h"
#include "../Engine/Logger.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Stage.h"
#include "../CrashReporter/Public/CrashReporter.h"
#include <tlhelp32.h>
#include <cstring>
#include <initializer_list>

namespace Nihon
{
    namespace CurlFallback
    {
        constexpr uint32_t CURLOPT_WRITEDATA_VAL = 10001;
        constexpr uint32_t CURLOPT_URL_VAL = 10002;
        constexpr uint32_t CURLOPT_WRITEFUNCTION_VAL = 20011;
        constexpr uint32_t CURLOPT_SSL_VERIFYPEER_VAL = 64;
        constexpr uint32_t CURLOPT_SSL_VERIFYHOST_VAL = 81;
        constexpr uint32_t CURLOPT_SSL_CTX_DATA_VAL = 10109;
        constexpr uint32_t CURLOPT_PINNEDPUBLICKEY_VAL = 10230;
        constexpr uint32_t CURLOPT_SSL_CTX_FUNCTION_VAL = 20108;
        constexpr uint32_t CURLOPT_SSL_VERIFYSTATUS_VAL = 232;

        using SetoptObserverFn = void* (*)(void* handle, uint32_t option, void* value);
        inline SetoptObserverFn ValorantSetoptObserver = nullptr;

        constexpr uint32_t PatchLength = 14;
        constexpr uint32_t MaxStolen = 32;
        constexpr uint32_t SlotSize = 0x100;
        constexpr int MaxHooks = 32;

        enum Module : int
        {
            ModuleGame = 0,
            ModuleEos = 1,
            ModuleSteam = 2,
            ModuleAny = -1
        };

        struct HookRecord
        {
            uintptr_t target;
            uint8_t* slot;
            uint32_t stolen;
            int module;
            bool active;
            uint8_t original[MaxStolen];
        };

        inline HookRecord HookRecords[MaxHooks] = {};
        inline int HookCount = 0;
        inline uint8_t* SlotPool = nullptr;
        inline uint32_t SlotPoolUsed = 0;

        constexpr int RingSize = 64;
        constexpr size_t RingBuffer = 2048;
        inline char Ring[RingSize][RingBuffer] = {};
        inline volatile LONG RingIndex = 0;

        inline volatile LONG RedirectedCount = 0;

        inline bool LooksLikeScheme(const char* url, size_t& schemeLength)
        {
            if (!((url[0] >= 'a' && url[0] <= 'z') || (url[0] >= 'A' && url[0] <= 'Z')))
                return false;

            size_t n = 1;
            while (n < 16)
            {
                char c = url[n];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')
                    n++;
                else
                    break;
            }

            if (url[n] != ':' || url[n + 1] != '/' || url[n + 2] != '/')
                return false;

            schemeLength = n;
            return true;
        }

        inline const char* ResolveRedirectTarget(const char* url)
        {
            size_t schemeLength = 0;
            if (!LooksLikeScheme(url, schemeLength))
                return url;

            const char* authority = url + schemeLength + 3;
            const char* authorityEnd = authority;
            while (*authorityEnd && *authorityEnd != '/' && *authorityEnd != '?' && *authorityEnd != '#')
                authorityEnd++;

            const char* hostBegin = authority;
            for (const char* q = authority; q < authorityEnd; q++)
                if (*q == '@')
                    hostBegin = q + 1;

            const char* hostEnd = authorityEnd;
            for (const char* q = authorityEnd; q > hostBegin;)
            {
                --q;
                if (*q == ']')
                    break;
                if (*q == ':')
                {
                    hostEnd = q;
                    break;
                }
            }

            size_t hostLength = (size_t)(hostEnd - hostBegin);
            if (hostLength == 0 || hostLength > 255)
                return url;

            const char* tail = authorityEnd;
            size_t tailLength = strlen(tail);

            wchar_t host[256];
            for (size_t i = 0; i < hostLength; i++)
                host[i] = (wchar_t)(unsigned char)hostBegin[i];

            wchar_t path[1024];
            size_t pathLength = 0;
            while (pathLength < 1023 && tail[pathLength] && tail[pathLength] != '?' && tail[pathLength] != '#')
            {
                path[pathLength] = (wchar_t)(unsigned char)tail[pathLength];
                pathLength++;
            }
            if (pathLength == 0)
                path[pathLength++] = L'/';

            if (Options::RedType == RedirectType::Valorant &&
                schemeLength == 5 &&
                _strnicmp(url, "https://127.0.0.1:", 18) == 0)
            {
                const size_t fullLen = strlen(url);
                if (fullLen < RingBuffer)
                {
                    char* out = Ring[(uint32_t)InterlockedIncrement(&RingIndex) % RingSize];
                    memcpy(out, "http://", 7);
                    memcpy(out + 7, url + 8, fullLen - 7);
                    if (Logger::Enabled())
                    {
                        wchar_t from[512], to[512];
                        if (MultiByteToWideChar(CP_UTF8, 0, url, -1, from, 512) > 0 && MultiByteToWideChar(CP_UTF8, 0, out, -1, to, 512) > 0)
                            Logger::UrlFound(L"curl", from, true, to);
                    }
                    return out;
                }
            }

            if (!Redirection::ShouldRedirect(std::wstring_view(host, hostLength), std::wstring_view(path, pathLength)))
            {
                if (Logger::Enabled())
                {
                    wchar_t shown[512];
                    if (MultiByteToWideChar(CP_UTF8, 0, url, -1, shown, 512) > 0)
                        Logger::UrlFound(L"curl", shown, false, nullptr);
                }
                return url;
            }

            const std::string& backend = Redirection::BackendBaseNarrow();
            if (backend.empty())
                return url;

            const bool needsSlash = tailLength == 0 || tail[0] != '/';
            const size_t total = backend.size() + (needsSlash ? 1 : 0) + tailLength;
            if (total + 1 > RingBuffer)
                return url;

            InterlockedIncrement(&RedirectedCount);
            char* out = Ring[(uint32_t)InterlockedIncrement(&RingIndex) % RingSize];
            memcpy(out, backend.data(), backend.size());
            size_t cursor = backend.size();
            if (needsSlash)
                out[cursor++] = '/';
            memcpy(out + cursor, tail, tailLength + 1);

            if (Logger::Enabled())
            {
                wchar_t from[512], to[512];
                if (MultiByteToWideChar(CP_UTF8, 0, url, -1, from, 512) > 0 && MultiByteToWideChar(CP_UTF8, 0, out, -1, to, 512) > 0)
                    Logger::UrlFound(L"curl", from, true, to);
            }

            return out;
        }

        inline void* __cdecl RedirectSetopt(void* handle, unsigned __int64 option, void* value)
        {
            if (!handle)
                return value;

            if (Options::Mode == RedirectMode::Dumper)
            {
                __try
                {
                    SetStage("dumper:setopt");
                    return Dumper::OnCurlSetopt(handle, (uint32_t)option, value);
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return value;
                }
            }

            const uint32_t opt32 = (uint32_t)option;
            if (opt32 == CURLOPT_SSL_VERIFYPEER_VAL ||
                opt32 == CURLOPT_SSL_VERIFYHOST_VAL ||
                opt32 == CURLOPT_SSL_VERIFYSTATUS_VAL)
                return (void*)0;

            if (opt32 == CURLOPT_PINNEDPUBLICKEY_VAL ||
                opt32 == CURLOPT_SSL_CTX_FUNCTION_VAL ||
                opt32 == CURLOPT_SSL_CTX_DATA_VAL)
                return nullptr;

            if (Options::RedType == RedirectType::Valorant && ValorantSetoptObserver &&
                (opt32 == CURLOPT_WRITEDATA_VAL || opt32 == CURLOPT_WRITEFUNCTION_VAL))
            {
                __try
                {
                    return ValorantSetoptObserver(handle, opt32, value);
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return value;
                }
            }

            if (!value || opt32 != CURLOPT_URL_VAL)
                return value;

            __try
            {
                SetStage("curl:setopt");
                const char* resolved = ResolveRedirectTarget((const char*)value);
                if (Options::RedType == RedirectType::Valorant && ValorantSetoptObserver)
                    ValorantSetoptObserver(handle, opt32, (void*)resolved);
                return (void*)resolved;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return value;
            }
        }

        namespace Freezer
        {
            constexpr int MaxThreads = 2048;
            inline DWORD Ids[MaxThreads];
            inline HANDLE Handles[MaxThreads];
            inline volatile LONG Busy = 0;

            struct Scope
            {
                int count = 0;

                Scope()
                {
                    while (InterlockedCompareExchange(&Busy, 1, 0) != 0)
                        Sleep(1);

                    const DWORD self = GetCurrentThreadId();
                    const DWORD process = GetCurrentProcessId();
                    int idCount = 0;

                    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                    if (snapshot != INVALID_HANDLE_VALUE)
                    {
                        THREADENTRY32 entry{};
                        entry.dwSize = sizeof(entry);
                        if (Thread32First(snapshot, &entry))
                        {
                            do
                            {
                                if (entry.th32OwnerProcessID == process && entry.th32ThreadID != self && idCount < MaxThreads)
                                    Ids[idCount++] = entry.th32ThreadID;
                                entry.dwSize = sizeof(entry);
                            } while (Thread32Next(snapshot, &entry));
                        }
                        CloseHandle(snapshot);
                    }

                    for (int i = 0; i < idCount; i++)
                    {
                        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, Ids[i]);
                        if (!thread)
                            continue;

                        if (SuspendThread(thread) == (DWORD)-1)
                            CloseHandle(thread);
                        else
                            Handles[count++] = thread;
                    }
                }

                ~Scope()
                {
                    for (int i = 0; i < count; i++)
                    {
                        ResumeThread(Handles[i]);
                        CloseHandle(Handles[i]);
                    }
                    InterlockedExchange(&Busy, 0);
                }

                Scope(const Scope&) = delete;
                Scope& operator=(const Scope&) = delete;

                void Retarget(uintptr_t target, uint32_t stolen, uint8_t* trampoline)
                {
                    for (int i = 0; i < count; i++)
                    {
                        CONTEXT context;
                        context.ContextFlags = CONTEXT_CONTROL;
                        if (!GetThreadContext(Handles[i], &context))
                            continue;

                        if (context.Rip > target && context.Rip < target + stolen)
                        {
                            context.Rip = (DWORD64)(trampoline + (context.Rip - target));
                            SetThreadContext(Handles[i], &context);
                        }
                    }
                }
            };
        }

        inline uint8_t* AllocateSlot()
        {
            if (!SlotPool)
            {
                SlotPool = (uint8_t*)VirtualAlloc(nullptr, SlotSize * MaxHooks, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                SlotPoolUsed = 0;
                if (SlotPool)
                    FCrashReporter::AddKnownRegion("nihon-curl-stub", SlotPool, SlotSize * MaxHooks);
            }

            if (!SlotPool || SlotPoolUsed + SlotSize > SlotSize * MaxHooks)
                return nullptr;

            uint8_t* slot = SlotPool + SlotPoolUsed;
            SlotPoolUsed += SlotSize;
            return slot;
        }

        inline void EmitJumpAbsolute(uint8_t* at, uint64_t destination)
        {
            at[0] = 0xff;
            at[1] = 0x25;
            *(uint32_t*)(at + 2) = 0;
            *(uint64_t*)(at + 6) = destination;
        }

        inline bool InstallHookAtTarget(uintptr_t target, int module, const char* tag)
        {
            if (!target || !PE::IsExecutable(target))
                return false;

            for (int i = 0; i < HookCount; i++)
                if (HookRecords[i].target == target && HookRecords[i].active)
                    return true;

            if (HookCount >= MaxHooks)
                return false;

            if (!Patchfinder::HasVariadicSpillPrologue(target))
            {
                Logger::Warn("curlfallback", "%s 0x%llx has no variadic prologue, skipped", tag, (unsigned long long)target);
                return false;
            }

            const uint32_t stolen = Patchfinder::RelocatableLength(target, PatchLength);
            if (!stolen || stolen > MaxStolen)
            {
                Logger::Warn("curlfallback", "%s 0x%llx prologue can't be relocated, skipped", tag, (unsigned long long)target);
                return false;
            }

            uint8_t* slot = AllocateSlot();
            if (!slot)
                return false;

            uint8_t* trampoline = slot;
            uint8_t* stub = slot + 0x40;

            memcpy(trampoline, (const void*)target, stolen);
            EmitJumpAbsolute(trampoline + stolen, target + stolen);

            auto emit = [](uint8_t*& p, std::initializer_list<uint8_t> bytes)
            {
                for (uint8_t b : bytes)
                    *p++ = b;
            };

            uint8_t* p = stub;
            emit(p, {0x50});
            emit(p, {0x51});
            emit(p, {0x52});
            emit(p, {0x41, 0x50});
            emit(p, {0x41, 0x51});
            emit(p, {0x41, 0x52});
            emit(p, {0x41, 0x53});
            emit(p, {0x48, 0x83, 0xec, 0x60});
            emit(p, {0x0f, 0x11, 0x44, 0x24, 0x20});
            emit(p, {0x0f, 0x11, 0x4c, 0x24, 0x30});
            emit(p, {0x0f, 0x11, 0x54, 0x24, 0x40});
            emit(p, {0x0f, 0x11, 0x5c, 0x24, 0x50});
            emit(p, {0x48, 0xb8});
            *(uint64_t*)p = (uint64_t)&RedirectSetopt;
            p += 8;
            emit(p, {0xff, 0xd0});
            emit(p, {0x48, 0x89, 0x44, 0x24, 0x78});
            emit(p, {0x0f, 0x10, 0x44, 0x24, 0x20});
            emit(p, {0x0f, 0x10, 0x4c, 0x24, 0x30});
            emit(p, {0x0f, 0x10, 0x54, 0x24, 0x40});
            emit(p, {0x0f, 0x10, 0x5c, 0x24, 0x50});
            emit(p, {0x48, 0x83, 0xc4, 0x60});
            emit(p, {0x41, 0x5b});
            emit(p, {0x41, 0x5a});
            emit(p, {0x41, 0x59});
            emit(p, {0x41, 0x58});
            emit(p, {0x5a});
            emit(p, {0x59});
            emit(p, {0x58});
            EmitJumpAbsolute(p, (uint64_t)trampoline);

            FlushInstructionCache(GetCurrentProcess(), slot, SlotSize);

            HookRecord& record = HookRecords[HookCount];
            record = {};
            record.target = target;
            record.slot = slot;
            record.stolen = stolen;
            record.module = module;
            memcpy(record.original, (const void*)target, stolen);

            uint8_t patch[MaxStolen];
            memset(patch, 0xcc, sizeof(patch));
            EmitJumpAbsolute(patch, (uint64_t)stub);

            DWORD oldProtect = 0;
            if (!VirtualProtect((void*)target, stolen, PAGE_EXECUTE_READWRITE, &oldProtect))
                return false;

            {
                Freezer::Scope frozen;
                memcpy((void*)target, patch, stolen);
                FlushInstructionCache(GetCurrentProcess(), (void*)target, stolen);
                frozen.Retarget(target, stolen, trampoline);
            }

            DWORD ignored = 0;
            VirtualProtect((void*)target, stolen, oldProtect, &ignored);

            record.active = true;
            HookCount++;

            Logger::Info("curlfallback", "%s curl_easy_setopt hooked at 0x%llx (%u bytes moved)", tag,
                         (unsigned long long)target, stolen);
            return true;
        }

        inline int Uninstall(int module = ModuleAny)
        {
            int removed = 0;

            {
                Freezer::Scope frozen;
                for (int i = 0; i < HookCount; i++)
                {
                    HookRecord& record = HookRecords[i];
                    if (!record.active || (module != ModuleAny && record.module != module))
                        continue;

                    DWORD oldProtect = 0;
                    if (!VirtualProtect((void*)record.target, record.stolen, PAGE_EXECUTE_READWRITE, &oldProtect))
                        continue;

                    memcpy((void*)record.target, record.original, record.stolen);
                    FlushInstructionCache(GetCurrentProcess(), (void*)record.target, record.stolen);

                    DWORD ignored = 0;
                    VirtualProtect((void*)record.target, record.stolen, oldProtect, &ignored);

                    record.active = false;
                    removed++;
                }
            }

            if (removed)
                Logger::Info("curlfallback", "%d curl hook(s) removed, vtable hook is active", removed);
            return removed;
        }

        inline int ActiveHooks(int module = ModuleAny)
        {
            int active = 0;
            for (int i = 0; i < HookCount; i++)
                if (HookRecords[i].active && (module == ModuleAny || HookRecords[i].module == module))
                    active++;
            return active;
        }

        inline int HookModule(uint64_t module, int moduleId, const char* tag)
        {
            if (!module || !PE::Text(module))
            {
                Logger::Warn("curlfallback", "%s text section not found", tag);
                return 0;
            }

            uint64_t found[16] = {};
            size_t count = Patchfinder::FindCurlSetoptCandidates(module, found, 16, true);
            bool strict = true;

            if (count == 0)
            {

                count = Patchfinder::FindCurlSetoptCandidates(module, found, 4, false);
                strict = false;
                if (count)
                    Logger::Warn("curlfallback", "%s no strict curl_easy_setopt match, using %d prologue candidate(s)", tag, (int)count);
            }

            int hooked = 0;
            for (size_t i = 0; i < count; i++)
                if (InstallHookAtTarget((uintptr_t)found[i], moduleId, tag))
                    hooked++;

            Logger::Info("curlfallback", "%s scanned text section, %d candidates (%s), %d hooked", tag, (int)count,
                         strict ? "strict" : "relaxed", hooked);
            return hooked;
        }

        inline bool Install(uint64_t moduleBase, HMODULE eosModule)
        {
            Logger::Info("curlfallback", "call site scan starting, backend %ls", Options::BackendUrl.c_str());

            int total = 0;

            if (moduleBase)
            {
                for (int attempt = 0; attempt < 3 && total == 0; attempt++)
                {
                    if (attempt > 0)
                        Sleep(150);
                    total += HookModule(moduleBase, ModuleGame, "game");
                }
            }

            if (eosModule)
                total += HookModule((uint64_t)eosModule, ModuleEos, "eos");

            if (total == 0)
                Logger::Warn("curlfallback", "no curl_easy_setopt functions found in any module");

            return total > 0;
        }
    }
}

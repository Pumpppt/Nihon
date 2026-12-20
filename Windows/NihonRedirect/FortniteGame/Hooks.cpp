#include "../Engine/pch.h"
#include "Hooks.h"
#include "../Engine/Unreal.h"
#include "CurlFallback.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Logger.h"
#include "../Engine/Redirection.h"
#include "../Engine/Dumper.h"
#include "../Engine/Stage.h"
#include <iterator>

namespace Nihon
{
    namespace Hooks
    {
        namespace
        {
            const Patchfinder::StringNeedle ProcessRequestNeedles[] = {
                Patchfinder::Wide(L"STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Wide(L"%p: request (easy handle:%p) has been added to threaded queue for processing"),
                Patchfinder::Narrow("STAT_FCurlHttpRequest_ProcessRequest"),
            };

            constexpr const char* ReallocPattern = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC ? 48 8B F1 41 8B D8 48 8B 0D ? ? ? ?";

            // [0] game, [1] eos sdk. Signalled by NotifyRedirectVerified.
            HANDLE g_verified[2] = {nullptr, nullptr};
            volatile LONG g_requestCount = 0;
            volatile LONG g_memLeakFixed = 0;

            uint64_t FindProcessRequestRef(uint64_t module)
            {
                return Patchfinder::FindFirstStringRef(ProcessRequestNeedles, std::size(ProcessRequestNeedles), module);
            }

            // Old byte-walk, only used when the module has no usable .pdata entry.
            uint64_t FindFunctionStartHeuristic(uint64_t processRequestStr, bool isEos)
            {
                uint8_t sig1[] = {0x4c, 0x8b, 0xdc};
                uint8_t sig2[] = {0x48, 0x8b, 0xc4};
                uint8_t sig3[] = {0x48, 0x81, 0xec};
                uint8_t sig4[] = {0x48, 0x83, 0xec};
                uint8_t sig5[] = {0x40};
                uint8_t sig6[] = {0x48, 0x89, 0x5c};

                for (int i = 0; i < 2048; i++)
                {
                    if (isEos)
                    {
                        if (Patchfinder::CheckBytes(processRequestStr, i, sig6, 3, true))
                            return processRequestStr - i;
                        continue;
                    }

                    if (Patchfinder::CheckBytes(processRequestStr, i, sig1, 3, true) ||
                        Patchfinder::CheckBytes(processRequestStr, i, sig2, 3, true))
                        return processRequestStr - i;

                    if (Patchfinder::CheckBytes(processRequestStr, i, sig3, 3, true) ||
                        Patchfinder::CheckBytes(processRequestStr, i, sig4, 3, true))
                    {
                        for (int x = 0; x < 50; x++)
                        {
                            if (Patchfinder::CheckBytes(processRequestStr, i + x, sig5, 1, true))
                                return processRequestStr - i - x;
                            if (Patchfinder::CheckBytes(processRequestStr, i + x, sig1, 3, true) ||
                                Patchfinder::CheckBytes(processRequestStr, i + x, sig2, 3, true) ||
                                Patchfinder::CheckBytes(processRequestStr, i + x, sig6, 3, true))
                                break;
                        }
                    }
                }

                return 0;
            }

            // Plain data only, owns the __try. Writes one pointer into the vtable.
            bool PatchVtableSlot(uint64_t slot, void* hook, void** original, uint64_t processRequest)
            {
                __try
                {
                    DWORD oldProtect;
                    if (!VirtualProtect((void*)slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
                        return false;

                    // original first: the hook may run the instant the slot is written
                    if (original)
                        *original = (void*)processRequest;
                    *(void**)slot = hook;

                    VirtualProtect((void*)slot, sizeof(void*), oldProtect, &oldProtect);
                    return true;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            bool InitializeForModule(uint64_t module, void* hook, void** original, bool isEos, bool* foundButNoVtable,
                                     uint64_t knownRef = 0)
            {
                const char* moduleName = isEos ? "eossdk" : "fortniteclient";
                SetStage("hooks:find processrequest");

                uint64_t processRequestStr = knownRef ? knownRef : FindProcessRequestRef(module);
                if (!processRequestStr)
                {
                    Logger::Warn("hooks", "%s failed to find processrequest string ref", moduleName);
                    return false;
                }

                // exact start from the unwind table, byte-walk only if that comes back empty
                uint64_t processRequest = Patchfinder::FindFunctionStart(processRequestStr, module);
                if (processRequest)
                    Logger::Info("hooks", "%s processrequest at 0x%llx (pdata)", moduleName, (unsigned long long)processRequest);
                else
                    processRequest = FindFunctionStartHeuristic(processRequestStr, isEos);

                if (!processRequest)
                {
                    Logger::Warn("hooks", "%s failed to locate processrequest prologue", moduleName);
                    return false;
                }

                auto text = PE::Text(module);
                if (text && (processRequest < (uint64_t)text.begin || processRequest >= (uint64_t)text.begin + text.size))
                {
                    Logger::Warn("hooks", "%s processrequest outside text section, false positive", moduleName);
                    return false;
                }

                uint64_t processRequestVft = Patchfinder::FindPointerInRData(processRequest, module);
                if (!processRequestVft)
                {
                    if (foundButNoVtable)
                        *foundButNoVtable = true;
                    Logger::Warn("hooks", "%s vtable entry not found for processrequest", moduleName);
                    return false;
                }

                if (!PatchVtableSlot(processRequestVft, hook, original, processRequest))
                {
                    Logger::Error("hooks", "%s exception patching vtable", moduleName);
                    return false;
                }

                Logger::Info("hooks", "%s processrequest vtable hook installed (slot 0x%llx)", moduleName,
                             (unsigned long long)processRequestVft);
                return true;
            }

            // ---- mem leak fix -------------------------------------------------------------------------
            // The reference lib applies this after a handful of requests, not at start-up: the function it turns into
            // a bare `ret` is part of the request machinery, and patching it before the first requests went through
            // is the same thing as skipping a call the engine still needs while it initialises.
            uint64_t FindMemLeakTarget()
            {
                Patchfinder::Pattern pattern("48 89 5C 24 ?? 57 48 83 EC ?? 48 8B 01 4C 8B C2 48 8D 54 24 ? 48 8B D9 FF 50 30");
                Patchfinder::Pattern fallback("48 8B 01 4C 8D 41 08 48 FF 60 20");

                uint64_t address = pattern.Scan();
                if (!address)
                    address = fallback.Scan();
                return address;
            }

            void ApplyMemLeakFixImpl()
            {
                uint64_t address = FindMemLeakTarget();
                if (!address)
                {
                    Logger::Warn("hooks", "memory leak patch target not found");
                    return;
                }

                DWORD oldProtect;
                if (VirtualProtect((void*)address, 1, PAGE_EXECUTE_READWRITE, &oldProtect))
                {
                    *(uint8_t*)address = 0xc3;
                    VirtualProtect((void*)address, 1, oldProtect, &oldProtect);
                    Logger::Info("hooks", "memory leak patch applied at 0x%llx", (unsigned long long)address);
                }
            }

            void ApplyMemLeakFix()
            {
                if (!Options::FixMemLeakFortnite || InterlockedExchange(&g_memLeakFixed, 1) != 0)
                    return;

                __try
                {
                    SetStage("hooks:memleak fix");
                    ApplyMemLeakFixImpl();
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    Logger::Error("hooks", "exception applying memory leak patch");
                }
            }

            void OnGameRequest()
            {
                if (InterlockedIncrement(&g_requestCount) == 5)
                    ApplyMemLeakFix();
            }

            // ---- the hooks themselves -------------------------------------------------------------------
            // Whatever happens while redirecting, the original ProcessRequest always runs afterwards.
            bool ProcessRequestHook(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                {
                    OnGameRequest();
                    self->RedirectRequest(false);
                }

                SetStage("processrequest:original");
                return Unreal::FCurlHttpRequest::ProcessRequestOG(self);
            }

            bool ProcessRequestHookEos(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                    self->RedirectRequest(true);

                SetStage("processrequest:original eos");
                return Unreal::FCurlHttpRequest::ProcessRequestOG__EOS(self);
            }

            // Curl-only mode never sees the vtable hook's 5th request, so give the engine time to settle instead.
            DWORD WINAPI DelayedMemLeakThread(LPVOID)
            {
                Sleep(25000);
                ApplyMemLeakFix();
                return 0;
            }
        }

        void NotifyRedirectVerified(bool isEos)
        {
            HANDLE event = g_verified[isEos ? 1 : 0];
            if (event)
                SetEvent(event);
        }

        void Init()
        {
            SetStage("hooks:init");

            Unreal::backend.String = Options::BackendUrl.data();
            Unreal::backend.Length = (uint32_t)Options::BackendUrl.size() + 1;
            Unreal::backend.MaxSize = (uint32_t)Options::BackendUrl.size() + 1;

            Redirection::Prepare();

            g_verified[0] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_verified[1] = CreateEventW(nullptr, TRUE, FALSE, nullptr);

            Logger::Info("hooks", "fortnite redirect engine starting");

            const uint64_t gameModule = PE::ImageBase;
            if (!gameModule)
            {
                Logger::Error("hooks", "main module base unknown, nothing to hook");
                return;
            }

            Patchfinder::Pattern reallocPattern(ReallocPattern);
            Unreal::FMemory__Realloc = reallocPattern.Scan(gameModule, false);

            if (Unreal::FMemory__Realloc)
                Logger::Info("hooks", "fmemory realloc found at 0x%llx", (unsigned long long)Unreal::FMemory__Realloc);
            else
                Logger::Warn("hooks", "fmemory realloc not found yet, redirect still works, request urls are leaked until it is");

            HMODULE eosModule = GetModuleHandleA("EOSSDK-Win64-Shipping");
            if (!eosModule)
                eosModule = LoadLibraryA("EOSSDK-Win64-Shipping");

            if (Options::Mode == RedirectMode::Dumper)
            {
                Dumper::Init("fortnite");
                SetStage("hooks:dumper curl");
                if (CurlFallback::Install(gameModule, eosModule))
                    Logger::Info("hooks", "fortnite dumper mode ready (no redirection, capturing requests and responses)");
                else
                    Logger::Error("hooks", "fortnite dumper mode failed to hook curl_easy_setopt");
                SetStage("hooks:ready");
                return;
            }

            bool gameHooked = false;
            bool permanentFail = false;
            bool curlInstalled = false;

            // 1. curl_easy_setopt first: nothing may leave unredirected while processrequest is still being looked for
            SetStage("hooks:curl fallback");
            curlInstalled = CurlFallback::Install(gameModule, eosModule);

            // 2. then processrequest. As soon as it is hooked the curl hooks are not needed any more.
            const ULONGLONG deadline = GetTickCount64() + 4000;
            for (;;)
            {
                uint64_t ref = FindProcessRequestRef(gameModule);
                if (ref)
                {
                    bool foundButNoVtable = false;
                    gameHooked = InitializeForModule(gameModule, (void*)ProcessRequestHook,
                                                     (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG, false,
                                                     &foundButNoVtable, ref);
                    if (foundButNoVtable)
                    {
                        Logger::Warn("hooks", "processrequest found but no vtable match, permanent mismatch");
                        permanentFail = true;
                    }
                    if (gameHooked || permanentFail)
                        break;
                }

                if (GetTickCount64() >= deadline)
                    break;
                Sleep(20);
            }

            if (gameHooked)
            {
                if (!Unreal::FMemory__Realloc)
                {
                    Patchfinder::Pattern reallocRetry(ReallocPattern);
                    for (int r = 0; r < 40 && !Unreal::FMemory__Realloc; r++)
                    {
                        Unreal::FMemory__Realloc = reallocRetry.Scan(gameModule, false);
                        if (!Unreal::FMemory__Realloc)
                            Sleep(25);
                    }
                }

                bool eosHooked = false;
                if (eosModule)
                    eosHooked = InitializeForModule((uint64_t)eosModule, (void*)ProcessRequestHookEos,
                                                    (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG__EOS, true, nullptr);

                // processrequest is in: undo the curl hooks (game, and eos only if its own vtable hook landed)
                if (curlInstalled)
                {
                    CurlFallback::Uninstall(CurlFallback::ModuleGame);
                    if (eosHooked)
                        CurlFallback::Uninstall(CurlFallback::ModuleEos);
                }

                Logger::Info("hooks", "fortnite redirect engine ready, processrequest hooked, curl hooks removed");
                SetStage("hooks:ready");
                return;
            }

            if (!curlInstalled)
                Logger::Error("hooks", "all redirect strategies failed, no redirect active");
            else
                Logger::Info("hooks", "fortnite redirect engine ready, curl fallback active");

            // the mem leak fix normally waits for the 5th request seen by the vtable hook, which will never come here
            HANDLE delayed = CreateThread(nullptr, 0, DelayedMemLeakThread, nullptr, 0, nullptr);
            if (delayed)
                CloseHandle(delayed);
            SetStage("hooks:ready");
        }
    }
}

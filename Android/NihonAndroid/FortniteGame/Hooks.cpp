#include "Hooks.h"
#include "CurlFallback.h"
#include "../Engine/Logger.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Redirection.h"
#include "../Engine/Stage.h"
#include "../Engine/Unreal.h"
#include "../ThirdParty/dobby/dobby.h"
#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <unistd.h>

namespace Nihon
{
    namespace Hooks
    {
        namespace
        {
            const char* const GameLibCandidates[] = {
                "libUnreal.so",
                "libUE4.so",
            };

            const char* const EosLibCandidates[] = {
                "libEOSSDK.so",
                "libEOSSDK-Android-Shipping.so",
            };

            const char* const BptLibCandidates[] = {
                "libBuildPatchTool.so",
            };

            const Patchfinder::StringNeedle ProcessRequestNeedles[] = {
                Patchfinder::Wide16(u"STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Wide16(u"%p: request (easy handle:%p) has been added to threaded queue for processing"),
                Patchfinder::Narrow("STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Narrow("%p: request (easy handle:%p) has been added to threaded queue for processing"),
            };

            std::atomic<bool> g_gameHooked{false};
            std::atomic<bool> g_eosHooked{false};
            std::atomic<bool> g_curlGameInstalled{false};
            std::atomic<bool> g_curlEosInstalled{false};
            std::atomic<bool> g_curlBptInstalled{false};

            uint64_t FindProcessRequestRef(const Elf::ModuleInfo& mod)
            {
                return Patchfinder::FindFirstStringRef(ProcessRequestNeedles,
                                                       sizeof(ProcessRequestNeedles) / sizeof(ProcessRequestNeedles[0]),
                                                       mod);
            }

            bool ProcessRequestHook(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                    self->RedirectRequest(false);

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

            bool InitializeForModule(const Elf::ModuleInfo& mod, void* hook, void** original, bool isEos)
            {
                const char* tag = isEos ? "eossdk" : "fortnite";
                SetStage("hooks:find processrequest");

                uint64_t ref = FindProcessRequestRef(mod);
                if (!ref)
                {
                    Logger::Info("hooks", "%s processrequest string ref not found (may be pre-18.40 curl build)", tag);
                    return false;
                }

                uint64_t processRequest = Patchfinder::FindFunctionStart(ref, mod);
                if (!processRequest)
                {
                    Logger::Warn("hooks", "%s failed to locate processrequest start from ref 0x%llx",
                                 tag, (unsigned long long)ref);
                    return false;
                }

                // If the string xref landed in an outlined cold helper (e.g. UE_LOG helper not in any vtable),
                // walk up to 3 caller levels to find the enclosing virtual FCurlHttpRequest::ProcessRequest.
                uint64_t vtableSlot = Patchfinder::FindPointerInRelro(processRequest, mod);
                if (!vtableSlot)
                {
                    uint64_t level[8] = {processRequest};
                    size_t levelCount = 1;
                    for (int depth = 1; depth <= 3 && levelCount && !vtableSlot; depth++)
                    {
                        uint64_t next[8]{};
                        size_t nextCount = 0;
                        for (size_t i = 0; i < levelCount && !vtableSlot; i++)
                        {
                            uint64_t sites[8]{};
                            size_t siteCount = Patchfinder::FindCallSites(level[i], mod, sites, 8);
                            for (size_t s = 0; s < siteCount && nextCount < 8; s++)
                            {
                                uint64_t caller = Patchfinder::FindFunctionStart(sites[s], mod);
                                if (!caller)
                                    continue;
                                uint64_t slot = Patchfinder::FindPointerInRelro(caller, mod);
                                if (slot)
                                {
                                    processRequest = caller;
                                    vtableSlot = slot;
                                    Logger::Info("hooks", "%s resolved outlined helper -> ProcessRequest %d level(s) up",
                                                 tag, depth);
                                    break;
                                }
                                bool dup = false;
                                for (size_t k = 0; k < nextCount; k++)
                                    if (next[k] == caller) { dup = true; break; }
                                if (!dup)
                                    next[nextCount++] = caller;
                            }
                        }
                        for (size_t k = 0; k < nextCount; k++)
                            level[k] = next[k];
                        levelCount = nextCount;
                    }
                }

                Logger::Info("hooks", "%s processrequest found at 0x%llx (offset 0x%llx)",
                             tag, (unsigned long long)processRequest, (unsigned long long)(processRequest - mod.base));

                int hookRes = -1;
                {
                    std::lock_guard<std::mutex> lock(CurlFallback::DobbyMutex);
                    hookRes = DobbyHook((void*)processRequest, hook, original);
                }

                if (hookRes != 0)
                {
                    Logger::Error("hooks", "%s DobbyHook failed on processrequest at 0x%llx",
                                  tag, (unsigned long long)processRequest);
                    return false;
                }

                Logger::Info("hooks", "%s processrequest hooked via Dobby!", tag);
                return true;
            }

            void* SecondaryLibWatcherThread(void*)
            {
                for (int i = 0; i < 300; i++) // Wait up to 30s for lazy-loaded EOS SDK / BuildPatchTool
                {
                    if (Options::UseEos && (!g_curlEosInstalled.load() || !g_eosHooked.load()))
                    {
                        Elf::ModuleInfo eosMod{};
                        if (Elf::FindFirstModule(EosLibCandidates, sizeof(EosLibCandidates) / sizeof(EosLibCandidates[0]), eosMod))
                        {
                            Elf::RefreshMemoryMap();
                            if (!g_curlEosInstalled.load() && CurlFallback::HookModule(eosMod, CurlFallback::ModuleEos, "eos") > 0)
                                g_curlEosInstalled.store(true);

                            if (Options::UseProcessRequest && !g_eosHooked.load() &&
                                InitializeForModule(eosMod, (void*)&ProcessRequestHookEos,
                                                    (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG__EOS, true))
                            {
                                g_eosHooked.store(true);
                            }
                        }
                    }

                    if (!g_curlBptInstalled.load())
                    {
                        Elf::ModuleInfo bptMod{};
                        if (Elf::FindFirstModule(BptLibCandidates, sizeof(BptLibCandidates) / sizeof(BptLibCandidates[0]), bptMod))
                        {
                            Elf::RefreshMemoryMap();
                            if (CurlFallback::HookModule(bptMod, CurlFallback::ModuleBpt, "bpt") > 0)
                                g_curlBptInstalled.store(true);
                        }
                    }

                    if ((!Options::UseEos || g_eosHooked.load() || g_curlEosInstalled.load()) && g_curlBptInstalled.load())
                        return nullptr;
                    usleep(100000); // 100ms
                }
                return nullptr;
            }
        }

        void NotifyRedirectVerified(bool isEos)
        {
            // Keep both CurlFallback (curl_easy_setopt) and ProcessRequest active so any
            // direct curl callers (e.g. BuildPatch/IoStore) are caught alongside FCurlHttpRequest.
            Logger::Info("hooks", "%s ProcessRequest verified; keeping CurlFallback active alongside ProcessRequest",
                         isEos ? "eos" : "game");
        }

        void Init()
        {
            SetStage("hooks:init");
            Redirection::Prepare();
            Logger::Info("hooks", "nihon android redirect engine starting");

            // Wait up to 15s for libUnreal.so, libUE4.so, or libBuildPatchTool.so (:downloadservice) to be mapped
            Elf::ModuleInfo gameMod{};
            Elf::ModuleInfo bptMod{};
            bool hasGame = false;
            bool hasBpt = false;
            for (int i = 0; i < 600; i++)
            {
                hasGame = Elf::FindFirstModule(GameLibCandidates, sizeof(GameLibCandidates) / sizeof(GameLibCandidates[0]), gameMod);
                hasBpt = Elf::FindFirstModule(BptLibCandidates, sizeof(BptLibCandidates) / sizeof(BptLibCandidates[0]), bptMod);
                if (hasGame || hasBpt)
                    break;
                usleep(25000); // 25ms
            }

            if (!hasGame && !hasBpt)
            {
                Logger::Error("hooks", "no supported game/downloader library loaded within timeout");
                return;
            }

            Elf::RefreshMemoryMap();
            if (hasGame)
                Logger::Info("hooks", "detected game module: %s at 0x%llx", gameMod.name, (unsigned long long)gameMod.base);
            if (hasBpt)
                Logger::Info("hooks", "detected downloader module: %s at 0x%llx", bptMod.name, (unsigned long long)bptMod.base);

            Elf::ModuleInfo eosMod{};
            bool hasEos = Options::UseEos &&
                          Elf::FindFirstModule(EosLibCandidates, sizeof(EosLibCandidates) / sizeof(EosLibCandidates[0]), eosMod);
            if (hasEos)
                Logger::Info("hooks", "detected eos module: %s at 0x%llx", eosMod.name, (unsigned long long)eosMod.base);

            // 1. Install CurlFallback FIRST so no early request goes unredirected
            SetStage("hooks:curl fallback");
            if (hasGame && CurlFallback::HookModule(gameMod, CurlFallback::ModuleGame, "game") > 0)
                g_curlGameInstalled.store(true);
            if (hasEos && CurlFallback::HookModule(eosMod, CurlFallback::ModuleEos, "eos") > 0)
                g_curlEosInstalled.store(true);
            if (hasBpt && CurlFallback::HookModule(bptMod, CurlFallback::ModuleBpt, "bpt") > 0)
                g_curlBptInstalled.store(true);

            // 2. Try finding and hooking ProcessRequest (18.40+ UE & 22.40+ EOS).
            //    CurlFallback stays active until ProcessRequest verifies its SetURL slot on the first request.
            if (Options::UseProcessRequest)
            {
                SetStage("hooks:processrequest");
                if (hasGame && InitializeForModule(gameMod, (void*)&ProcessRequestHook,
                                                   (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG, false))
                {
                    g_gameHooked.store(true);
                    Logger::Info("hooks", "game ProcessRequest hooked; keeping curl fallback active alongside ProcessRequest");
                }

                if (hasEos && InitializeForModule(eosMod, (void*)&ProcessRequestHookEos,
                                                  (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG__EOS, true))
                {
                    g_eosHooked.store(true);
                    Logger::Info("hooks", "eos ProcessRequest hooked; keeping eos curl fallback active alongside ProcessRequest");
                }
            }

            if ((Options::UseEos && !hasEos) || !hasBpt)
            {
                pthread_t watchThread{};
                if (pthread_create(&watchThread, nullptr, SecondaryLibWatcherThread, nullptr) == 0)
                    pthread_detach(watchThread);
            }

            if (!g_gameHooked.load() && !g_curlGameInstalled.load() && !g_curlBptInstalled.load())
                Logger::Error("hooks", "all redirect strategies failed");
            else if (g_gameHooked.load())
                Logger::Info("hooks", "nihon redirect ready (ProcessRequest + CurlFallback guard)");
            else
                Logger::Info("hooks", "nihon redirect ready (CurlFallback active)");

            SetStage("hooks:ready");
        }
    }
}

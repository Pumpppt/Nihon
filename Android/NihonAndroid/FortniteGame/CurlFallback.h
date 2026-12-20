#pragma once
#include "../Engine/Logger.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Redirection.h"
#include "../Engine/Stage.h"
#include "../ThirdParty/dobby/dobby.h"
#include <atomic>
#include <cstring>
#include <dlfcn.h>
#include <mutex>

namespace Nihon
{
    namespace CurlFallback
    {
        constexpr int CURLOPT_URL_VAL = 10002;
        constexpr int CURLOPT_SSL_VERIFYPEER_VAL = 64;
        constexpr int CURLOPT_SSL_VERIFYHOST_VAL = 81;

        enum Module : int
        {
            ModuleGame = 0,
            ModuleEos = 1,
            ModuleBpt = 2,
            ModuleAny = -1
        };

        using SetoptFn = int (*)(void*, int, void*);

        constexpr int MaxHooks = 12;
        struct HookRecord
        {
            uintptr_t target = 0;
            int module = ModuleGame;
            bool active = false;
            SetoptFn original = nullptr;
        };

        inline HookRecord HookRecords[MaxHooks]{};
        inline std::atomic<bool> UrlRedirectPaused[3]{false, false, false};
        inline std::atomic<int> RedirectedCount{0};
        inline std::mutex DobbyMutex;

        // Static ring buffer so curl_easy_setopt never depends on thread_local or heap lifetime
        constexpr int RingSize = 64;
        constexpr size_t RingBuffer = 2048;
        inline char Ring[RingSize][RingBuffer]{};
        inline std::atomic<uint32_t> RingIndex{0};

        inline bool LooksLikeScheme(const char* url, size_t& schemeLength)
        {
            if (!url)
                return false;
            if (!((url[0] >= 'a' && url[0] <= 'z') || (url[0] >= 'A' && url[0] <= 'Z')))
                return false;

            size_t n = 1;
            while (n < 16)
            {
                char c = url[n];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')
                {
                    n++;
                }
                else
                {
                    break;
                }
            }

            if (url[n] != ':' || url[n + 1] != '/' || url[n + 2] != '/')
                return false;

            schemeLength = n;
            return true;
        }

        inline const char* ModuleTag(int moduleId)
        {
            switch (moduleId)
            {
            case ModuleGame: return "curl:game";
            case ModuleEos: return "curl:eos";
            case ModuleBpt: return "curl:bpt";
            default: return "curl";
            }
        }

        inline const char* ResolveRedirectTarget(const char* url, const char* logTag)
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

            char path[1024];
            size_t pathLength = 0;
            while (pathLength < sizeof(path) - 1 && tail[pathLength] && tail[pathLength] != '?' && tail[pathLength] != '#')
            {
                path[pathLength] = tail[pathLength];
                pathLength++;
            }
            if (pathLength == 0)
                path[pathLength++] = '/';

            if (!Redirection::ShouldRedirect(std::string_view(hostBegin, hostLength), std::string_view(path, pathLength)))
            {
                Logger::UrlFound(logTag, url, false, nullptr);
                return url;
            }

            const std::string& backend = Redirection::BackendBase();
            if (backend.empty())
                return url;

            const bool needsSlash = tailLength == 0 || tail[0] != '/';
            const size_t total = backend.size() + (needsSlash ? 1 : 0) + tailLength;
            if (total + 1 > RingBuffer)
                return url;

            RedirectedCount.fetch_add(1, std::memory_order_relaxed);
            uint32_t slot = RingIndex.fetch_add(1, std::memory_order_relaxed) % RingSize;
            char* out = Ring[slot];

            memcpy(out, backend.data(), backend.size());
            size_t cursor = backend.size();
            if (needsSlash)
                out[cursor++] = '/';
            memcpy(out + cursor, tail, tailLength + 1);

            Logger::UrlFound(logTag, url, true, out);
            return out;
        }

        inline int HandleSetopt(int slotIndex, void* handle, int option, void* value)
        {
            SetoptFn og = HookRecords[slotIndex].original;
            if (!og)
                return -1;

            int mod = HookRecords[slotIndex].module;
            if (option == CURLOPT_URL_VAL && value != nullptr &&
                (mod < 0 || mod > 2 || !UrlRedirectPaused[mod].load(std::memory_order_relaxed)))
            {
                SetStage("curl:setopt");
                if (Elf::IsReadable(value, 1))
                {
                    const char* newUrl = ResolveRedirectTarget(static_cast<const char*>(value), ModuleTag(mod));
                    return og(handle, option, (void*)newUrl);
                }
            }
            else if (Options::BypassSsl && (option == CURLOPT_SSL_VERIFYPEER_VAL || option == CURLOPT_SSL_VERIFYHOST_VAL))
            {
                return og(handle, option, nullptr);
            }

            return og(handle, option, value);
        }

        template <int Index>
        inline int SetoptDetour(void* handle, int option, void* value)
        {
            return HandleSetopt(Index, handle, option, value);
        }

        inline void* GetDetourForSlot(int index)
        {
            switch (index)
            {
            case 0: return (void*)&SetoptDetour<0>;
            case 1: return (void*)&SetoptDetour<1>;
            case 2: return (void*)&SetoptDetour<2>;
            case 3: return (void*)&SetoptDetour<3>;
            case 4: return (void*)&SetoptDetour<4>;
            case 5: return (void*)&SetoptDetour<5>;
            case 6: return (void*)&SetoptDetour<6>;
            case 7: return (void*)&SetoptDetour<7>;
            case 8: return (void*)&SetoptDetour<8>;
            case 9: return (void*)&SetoptDetour<9>;
            case 10: return (void*)&SetoptDetour<10>;
            case 11: return (void*)&SetoptDetour<11>;
            default: return nullptr;
            }
        }

        inline bool InstallHookAtTarget(uintptr_t target, int moduleId, const char* tag)
        {
            if (!target || !Elf::IsExecutable(target))
                return false;

            int freeSlot = -1;
            for (int i = 0; i < MaxHooks; i++)
            {
                if (HookRecords[i].target == target && HookRecords[i].active)
                    return true;
                if (!HookRecords[i].active && freeSlot < 0)
                    freeSlot = i;
            }

            if (freeSlot < 0)
                return false;

            void* detour = GetDetourForSlot(freeSlot);
            if (!detour)
                return false;

            HookRecords[freeSlot].target = target;
            HookRecords[freeSlot].module = moduleId;
            HookRecords[freeSlot].original = nullptr;

            int hookRes = -1;
            {
                std::lock_guard<std::mutex> lock(DobbyMutex);
                hookRes = DobbyHook((void*)target, detour, (void**)&HookRecords[freeSlot].original);
            }

            if (hookRes == 0)
            {
                HookRecords[freeSlot].active = true;
                Logger::Info("curlfallback", "%s curl_easy_setopt hooked at 0x%llx (slot %d)",
                             tag, (unsigned long long)target, freeSlot);
                return true;
            }

            HookRecords[freeSlot].target = 0;
            Logger::Warn("curlfallback", "%s DobbyHook failed at 0x%llx", tag, (unsigned long long)target);
            return false;
        }

        inline int HookModule(const Elf::ModuleInfo& mod, int moduleId, const char* tag)
        {
            if (!mod)
                return 0;

            int hooked = 0;

            // 1. Symbol resolution via bionic dlopen/dlsym (5.21 - 18.30 exported curl_easy_setopt).
            //    Avoid DobbySymbolResolver because its /proc/self/maps ELF walker faults on Android 15/16 guard pages.
            void* sym = nullptr;
            void* dl = dlopen(mod.name, RTLD_NOLOAD | RTLD_LAZY);
            if (dl)
            {
                sym = dlsym(dl, "curl_easy_setopt");
                dlclose(dl);
            }

            if (sym && InstallHookAtTarget((uintptr_t)sym, moduleId, tag))
            {
                Logger::Info("curlfallback", "%s resolved curl_easy_setopt symbol at %p", tag, sym);
                return 1;
            }

            // 2. Dynamic ARM64 patchfinder for stripped 18.40+ / EOS binaries
            uint64_t found[8]{};
            size_t count = Patchfinder::FindCurlSetoptCandidates(mod, found, 8, true);
            bool strict = true;

            if (count == 0)
            {
                count = Patchfinder::FindCurlSetoptCandidates(mod, found, 4, false);
                strict = false;
                if (count)
                    Logger::Warn("curlfallback", "%s no strict curl_easy_setopt match, trying %zu relaxed candidate(s)", tag, count);
            }

            for (size_t i = 0; i < count; i++)
            {
                if (InstallHookAtTarget((uintptr_t)found[i], moduleId, tag))
                    hooked++;
            }

            Logger::Info("curlfallback", "%s scanned text, %zu candidate(s) (%s), %d hooked",
                         tag, count, strict ? "strict" : "relaxed", hooked);
            return hooked;
        }

        inline bool Install(const Elf::ModuleInfo& gameMod, const Elf::ModuleInfo& eosMod)
        {
            Logger::Info("curlfallback", "installing curl_easy_setopt hooks, backend %s", Options::BackendUrl.c_str());

            int total = 0;
            if (gameMod)
                total += HookModule(gameMod, ModuleGame, "game");
            if (eosMod && Options::UseEos)
                total += HookModule(eosMod, ModuleEos, "eos");

            if (total == 0)
                Logger::Warn("curlfallback", "no curl_easy_setopt functions found yet");

            return total > 0;
        }

        inline int Uninstall(int moduleId = ModuleAny)
        {
            // If SSL bypass is enabled, keep curl hook alive for options 64/81 and only stop URL rewriting
            if (Options::BypassSsl)
            {
                int paused = 0;
                if (moduleId == ModuleAny || moduleId == ModuleGame)
                {
                    UrlRedirectPaused[ModuleGame].store(true, std::memory_order_relaxed);
                    paused++;
                }
                if (moduleId == ModuleAny || moduleId == ModuleEos)
                {
                    UrlRedirectPaused[ModuleEos].store(true, std::memory_order_relaxed);
                    paused++;
                }
                if (moduleId == ModuleAny || moduleId == ModuleBpt)
                {
                    UrlRedirectPaused[ModuleBpt].store(true, std::memory_order_relaxed);
                    paused++;
                }
                Logger::Info("curlfallback", "bypassSsl=true: paused curl URL redirect (ProcessRequest active), keeping SSL bypass");
                return paused;
            }

            int removed = 0;
            std::lock_guard<std::mutex> lock(DobbyMutex);
            for (int i = 0; i < MaxHooks; i++)
            {
                HookRecord& rec = HookRecords[i];
                if (!rec.active || (moduleId != ModuleAny && rec.module != moduleId))
                    continue;

                if (DobbyDestroy((void*)rec.target) == 0)
                {
                    rec.active = false;
                    rec.target = 0;
                    removed++;
                }
                else
                {
                    UrlRedirectPaused[rec.module].store(true, std::memory_order_relaxed);
                    Logger::Warn("curlfallback", "DobbyDestroy failed at 0x%llx, paused URL redirect",
                                 (unsigned long long)rec.target);
                }
            }

            if (removed > 0)
                Logger::Info("curlfallback", "removed %d curl_easy_setopt hook(s), ProcessRequest is active", removed);

            return removed;
        }

        inline int ActiveHooks(int moduleId = ModuleAny)
        {
            int active = 0;
            for (int i = 0; i < MaxHooks; i++)
            {
                if (HookRecords[i].active && (moduleId == ModuleAny || HookRecords[i].module == moduleId))
                    active++;
            }
            return active;
        }
    }
}

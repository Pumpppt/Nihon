#include "ConsoleUnlocker.h"
#include "ConsoleOverlay.h"
#include "../Core/Logger.h"

#include "SDK/Basic.hpp"
#include "SDK/CoreUObject_structs.hpp"
#include "SDK/Chaos_structs.hpp"
#include "SDK/PhysicsCore_structs.hpp"
#include "SDK/InputCore_structs.hpp"
#include "SDK/Slate_structs.hpp"
#include "SDK/Engine_structs.hpp"
#include "SDK/MovieScene_structs.hpp"
#include "SDK/MovieSceneTracks_structs.hpp"
#include "SDK/SlateCore_structs.hpp"
#include "SDK/PropertyPath_structs.hpp"
#include "SDK/UMG_structs.hpp"
#include "SDK/CoreUObject_classes.hpp"
#include "SDK/MovieScene_classes.hpp"
#include "SDK/MovieSceneTracks_classes.hpp"
#include "SDK/PropertyAccess_structs.hpp"
#include "SDK/SlateCore_classes.hpp"
#include "SDK/AudioPlatformConfiguration_structs.hpp"
#include "SDK/DeveloperSettings_classes.hpp"
#include "SDK/PhysicsCore_classes.hpp"
#include "SDK/PacketHandler_classes.hpp"
#include "SDK/Engine_classes.hpp"

#include <cstring>
#include <vector>

namespace NihonConsole {

namespace {

constexpr uintptr_t kRvaIpGetSocketSubsystem    = 0x008A2790;
constexpr uintptr_t kRvaSocketSubsystemGet      = 0x01842ED0;
constexpr uintptr_t kRvaBroadcastNetworkFailure = 0x030AA250;
constexpr uintptr_t kRvaBroadcastTravelFailure  = 0x030AA330;
constexpr uintptr_t kRvaDisallowNetworkTravel   = 0x05182C90;

void* HookedClientIpGetSocketSubsystem(void* /*self*/) {
    using GetSockSubFn = void*(*)(const SDK::FName*);
    auto getSub = reinterpret_cast<GetSockSubFn>(SDK::InSDKUtils::GetImageBase() + kRvaSocketSubsystemGet);

    static SDK::FName s_WinName{};
    static bool s_WinNameInit = false;
    if (!s_WinNameInit) {
        SDK::FString winStr(L"WINDOWS");
        s_WinName = SDK::UKismetStringLibrary::Conv_StringToName(winStr);
        s_WinNameInit = true;
    }

    void* sub = getSub(&s_WinName);
    if (!sub) {
        SDK::FName noneName{};
        sub = getSub(&noneName);
    }
    return sub;
}

void InstallClientIpSocketSubsystemHook() {
    static std::atomic<bool> s_Hooked{ false };
    if (s_Hooked.exchange(true)) return;

    uintptr_t addr = SDK::InSDKUtils::GetImageBase() + kRvaIpGetSocketSubsystem;
    auto* target = reinterpret_cast<uint8_t*>(addr);
    uint8_t patch[14];
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *reinterpret_cast<uint32_t*>(patch + 2) = 0;
    *reinterpret_cast<uint64_t*>(patch + 6) = reinterpret_cast<uint64_t>(&HookedClientIpGetSocketSubsystem);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProt)) return;
    memcpy(target, patch, sizeof(patch));
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(patch));
    DWORD ignored = 0;
    VirtualProtect(target, sizeof(patch), oldProt, &ignored);
    Logger::Info("Client UIpNetDriver::GetSocketSubsystem hooked -> WINDOWS (WinSock2)");
}

void EnsureClientIpNetConnectionClass() {
    static wchar_t s_IpConnName[] = L"/Script/OnlineSubsystemUtils.IpConnection";
    static SDK::UClass* s_IpConnClass = nullptr;
    if (!s_IpConnClass) {
        s_IpConnClass = SDK::UObject::FindClass("Class OnlineSubsystemUtils.IpConnection");
    }
    if (SDK::UObject* cdo = SDK::UObject::FindObject("IpNetDriver /Script/OnlineSubsystemUtils.Default__IpNetDriver")) {
        auto* nd = static_cast<SDK::UNetDriver*>(cdo);
        if (!nd->NetConnectionClass && s_IpConnClass) {
            nd->NetConnectionClass = s_IpConnClass;
        }
        std::string cur = nd->NetConnectionClassName.IsValid() ? nd->NetConnectionClassName.ToString() : "";
        if (cur.empty() || cur.find("Steam") != std::string::npos) {
            nd->NetConnectionClassName = SDK::FString(s_IpConnName);
        }
    }
}

using ProcessEventFn = void(*)(const SDK::UObject*, SDK::UFunction*, void*);
ProcessEventFn g_OrigProcessEvent = nullptr;
uint8_t* g_PeTrampoline = nullptr;

using BroadcastTravelFailureFn = void(*)(SDK::UEngine*, SDK::UWorld*, uint8_t, const SDK::FString*);
BroadcastTravelFailureFn g_OrigBroadcastTravelFailure = nullptr;
uint8_t* g_TravelFailTrampoline = nullptr;

using BroadcastNetworkFailureFn = void(*)(SDK::UEngine*, SDK::UWorld*, SDK::UNetDriver*, uint8_t, const SDK::FString*);
BroadcastNetworkFailureFn g_OrigBroadcastNetworkFailure = nullptr;
uint8_t* g_NetFailTrampoline = nullptr;

bool InstallClientDetour(uintptr_t addr, size_t stealLen, void* detour, uint8_t** outTramp, void** outOrig) {
    auto* target = reinterpret_cast<uint8_t*>(addr);
    auto* tramp = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;

    memcpy(tramp, target, stealLen);
    tramp[stealLen + 0] = 0xFF;
    tramp[stealLen + 1] = 0x25;
    *reinterpret_cast<uint32_t*>(tramp + stealLen + 2) = 0;
    *reinterpret_cast<uint64_t*>(tramp + stealLen + 6) = addr + stealLen;
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);

    if (outTramp) *outTramp = tramp;
    if (outOrig) *outOrig = tramp;

    std::vector<uint8_t> patch(stealLen, 0x90);
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *reinterpret_cast<uint32_t*>(patch.data() + 2) = 0;
    *reinterpret_cast<uint64_t*>(patch.data() + 6) = reinterpret_cast<uint64_t>(detour);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch.data(), stealLen);
    FlushInstructionCache(GetCurrentProcess(), target, stealLen);
    DWORD ignored = 0;
    VirtualProtect(target, stealLen, oldProt, &ignored);
    return true;
}

void HookedClientTravelFailure(SDK::UEngine* engine, SDK::UWorld* world, uint8_t failureType, const SDK::FString* errorStr) {
    std::string err = (errorStr && errorStr->IsValid()) ? errorStr->ToString() : "";
    Logger::Warn("[ue-travel] Client TravelFailure(code=%u, error='%s')",
                 static_cast<unsigned>(failureType), err.c_str());
    if (g_OrigBroadcastTravelFailure) {
        g_OrigBroadcastTravelFailure(engine, world, failureType, errorStr);
    }
}

void HookedClientNetworkFailure(SDK::UEngine* engine, SDK::UWorld* world, SDK::UNetDriver* netDriver, uint8_t failureType, const SDK::FString* errorStr) {
    std::string err = (errorStr && errorStr->IsValid()) ? errorStr->ToString() : "";
    Logger::Warn("[ue-net] Client NetworkFailure(code=%u, error='%s')",
                 static_cast<unsigned>(failureType), err.c_str());
    if (g_OrigBroadcastNetworkFailure) {
        g_OrigBroadcastNetworkFailure(engine, world, netDriver, failureType, errorStr);
    }
}

int KeyNameToVK(const std::wstring& key) {
    if (_wcsicmp(key.c_str(), L"F8") == 0) return VK_F8;
    if (_wcsicmp(key.c_str(), L"F9") == 0) return VK_F9;
    if (_wcsicmp(key.c_str(), L"F10") == 0) return VK_F10;
    if (_wcsicmp(key.c_str(), L"Tilde") == 0 || key == L"~") return VK_OEM_3;
    return VK_F8;
}

void HookedProcessEvent(const SDK::UObject* obj, SDK::UFunction* func, void* parms) {
    if (ConsoleUnlocker::IsUnlocked() == false) {
        // Attempt native UConsole unlock safely on game thread once UEngine & Viewport exist
        static std::atomic<int> s_tries{ 0 };
        if ((s_tries.fetch_add(1) % 60) == 0) {
            ConsoleUnlocker::QueueCommand(L"__NIHON_UNLOCK_CONSOLE__");
        }
    }

    static std::atomic<bool> s_reentry{ false };
    if (!s_reentry.exchange(true)) {
        // Drain one queued command per tick on game thread
        // (implemented via static helper below)
        s_reentry.store(false);
    }

    if (g_OrigProcessEvent) {
        g_OrigProcessEvent(obj, func, parms);
    }
}

} // namespace

ConsoleConfig ConsoleUnlocker::LoadConfig(HMODULE selfModule) {
    ConsoleConfig cfg{};
    wchar_t path[MAX_PATH] = {};
    if (GetModuleFileNameW(selfModule, path, MAX_PATH) > 0) {
        std::wstring ini(path);
        size_t slash = ini.find_last_of(L"\\/");
        if (slash != std::wstring::npos) ini.resize(slash + 1);
        ini += L"NihonClient.ini";

        wchar_t keyBuf[64] = {};
        if (GetPrivateProfileStringW(L"Console", L"ConsoleKey", L"F8", keyBuf, 64, ini.c_str()) > 0) {
            cfg.ConsoleKey = keyBuf;
            cfg.ConsoleKeyVK = KeyNameToVK(cfg.ConsoleKey);
        }
        wchar_t addrBuf[128] = {};
        if (GetPrivateProfileStringW(L"Server", L"Address", L"127.0.0.1:7777", addrBuf, 128, ini.c_str()) > 0) {
            cfg.ServerAddress = addrBuf;
        }
    }
    return cfg;
}

bool ConsoleUnlocker::Start(HMODULE selfModule) {
    if (s_Running.exchange(true)) return true;
    s_SelfModule = selfModule;
    s_Config = LoadConfig(selfModule);

    ConsoleOverlay::Init();
    ConsoleOverlay::SetGameCommands({
        { "open 127.0.0.1:7777", "Connect to local Nihon Project Playtime Gameserver (port 7777)" },
        { "open /Game/Maps/Artist_Sublevels/Playtime_Factory/PlaytimeFactory_Main?listen", "Host Playtime Factory on port 7777" },
        { "open /Game/Maps/Artist_Sublevels/Theater/Theater_Main?listen", "Host Theater on port 7777" },
        { "open /Game/Maps/Artist_Sublevels/Recycle_Mill/0_Main_RecycleMill?listen", "Host Recycle Mill on port 7777" },
        { "open /Game/Maps/Artist_Sublevels/Misfit_Pit/0_Main_MisfitPit?listen", "Host Misfit Pit on port 7777" },
        { "open /Game/Maps/MP_MainMenu_New", "Return to Main Menu" },
        { "RestartLevel", "Restart current level" },
        { "stat fps", "Toggle FPS counter" },
        { "stat unit", "Toggle frame timing stats" },
        { "fov 100", "Set field of view" },
        { "slomo 1", "Set game speed multiplier" },
    });

    s_WorkerThread = CreateThread(nullptr, 0, &WorkerThread, selfModule, 0, nullptr);
    return true;
}

void ConsoleUnlocker::Stop() {
    s_Running.store(false);
    ConsoleOverlay::Shutdown();
    if (s_WorkerThread) {
        WaitForSingleObject(s_WorkerThread, 1500);
        CloseHandle(s_WorkerThread);
        s_WorkerThread = nullptr;
    }
}

void ConsoleUnlocker::QueueCommand(const std::wstring& cmd) {
    if (cmd.empty()) return;
    AcquireSRWLockExclusive(&s_CmdLock);
    s_PendingCommands.push(cmd);
    ReleaseSRWLockExclusive(&s_CmdLock);
}

void ConsoleUnlocker::RequestOpen(int mode) {
    ConsoleOverlay::SetMode(static_cast<ConsoleMode>(mode));
}

bool ConsoleUnlocker::UnlockNativeConsoleOnGameThread() {
    if (s_UnlockDone.load()) return true;

    SDK::UEngine* engine = SDK::UEngine::GetEngine();
    if (!engine || !engine->GameViewport) return false;

    SDK::UGameViewportClient* viewport = engine->GameViewport;
    if (viewport->ViewportConsole) {
        s_UnlockDone.store(true);
        Logger::Info("Native UE4 UConsole already present at 0x%llx",
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(viewport->ViewportConsole)));
        return true;
    }

    SDK::UClass* consoleClass = SDK::UConsole::StaticClass();
    if (!consoleClass) return false;

    SDK::UObject* spawned = SDK::UGameplayStatics::SpawnObject(consoleClass, viewport);
    if (!spawned) return false;

    viewport->ViewportConsole = static_cast<SDK::UConsole*>(spawned);
    s_UnlockDone.store(true);
    Logger::Info("Unlocked native UE4 UConsole at 0x%llx (F8 for Nihon overlay, ~ for UE console)",
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(spawned)));
    ConsoleOverlay::AddOutputLine(L"Project Playtime console unlocked! Use 'open 127.0.0.1:7777' to join host.");
    return true;
}

std::wstring ResolveLiveClientUsername(SDK::APlayerController* pc) {
    // 1. Check NihonRedirect's exact Steam username env var first (NIHON_STEAM_USERNAME)
    wchar_t envBuf[128] = {};
    if (GetEnvironmentVariableW(L"NIHON_STEAM_USERNAME", envBuf, 128) > 0 && envBuf[0] != L'\0') return envBuf;
    if (GetEnvironmentVariableW(L"NIHON_STEAM_NAME", envBuf, 128) > 0 && envBuf[0] != L'\0') return envBuf;
    if (GetEnvironmentVariableW(L"NIHON_USERNAME", envBuf, 128) > 0 && envBuf[0] != L'\0') return envBuf;

    // 2. Query emulated steam_api64.dll Steamworks v1.51 flat exports
    if (HMODULE hSteam = GetModuleHandleA("steam_api64.dll")) {
        const char* persona = nullptr;

        using GetFriendsFlatFn = void*(*)();
        using GetPersonaFlatFn = const char*(*)(void*);
        auto fnFriends17 = reinterpret_cast<GetFriendsFlatFn>(GetProcAddress(hSteam, "SteamAPI_SteamFriends_v017"));
        auto fnPersonaFlat = reinterpret_cast<GetPersonaFlatFn>(GetProcAddress(hSteam, "SteamAPI_ISteamFriends_GetPersonaName"));
        if (fnFriends17) {
            void* friends = fnFriends17();
            if (friends) {
                if (fnPersonaFlat) {
                    persona = fnPersonaFlat(friends);
                } else {
                    auto vtbl = *reinterpret_cast<void***>(friends);
                    if (vtbl && vtbl[0]) {
                        persona = reinterpret_cast<GetPersonaFlatFn>(vtbl[0])(friends);
                    }
                }
            }
        }
        if (!persona) {
            auto fnFriends = reinterpret_cast<GetFriendsFlatFn>(GetProcAddress(hSteam, "SteamFriends"));
            if (fnFriends) {
                void* friends = fnFriends();
                if (friends) {
                    auto vtbl = *reinterpret_cast<void***>(friends);
                    if (vtbl && vtbl[0]) {
                        persona = reinterpret_cast<GetPersonaFlatFn>(vtbl[0])(friends);
                    }
                }
            }
        }

        if (persona && persona[0] != '\0' && strcmp(persona, "Player") != 0) {
            int n = MultiByteToWideChar(CP_UTF8, 0, persona, -1, nullptr, 0);
            if (n > 1) {
                std::wstring w(static_cast<size_t>(n - 1), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, persona, -1, w.data(), n);
                return w;
            }
        }
    }

    // 3. Fallback: current PlayerState
    if (pc && pc->PlayerState && pc->PlayerState->PlayerNamePrivate.IsValid()) {
        std::string cur = pc->PlayerState->PlayerNamePrivate.ToString();
        if (!cur.empty() && cur != "Player") {
            int n = MultiByteToWideChar(CP_UTF8, 0, cur.c_str(), static_cast<int>(cur.size()), nullptr, 0);
            if (n > 0) {
                std::wstring w(static_cast<size_t>(n), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, cur.c_str(), static_cast<int>(cur.size()), w.data(), n);
                return w;
            }
        }
    }
    return {};
}

void ConsoleUnlocker::ExecuteCommandOnGameThread(const std::wstring& cmd) {
    if (cmd == L"__NIHON_UNLOCK_CONSOLE__") {
        UnlockNativeConsoleOnGameThread();
        return;
    }

    // Allow network travel & force IpNetDriver over SteamNetDriver so 'open 127.0.0.1:7777' connects over UDP cleanly.
    auto* disallow = reinterpret_cast<uint8_t*>(SDK::InSDKUtils::GetImageBase() + kRvaDisallowNetworkTravel);
    if (disallow && *disallow != 0) *disallow = 0;

    if (SDK::UEngine* engine = SDK::UEngine::GetEngine()) {
        auto& defs = engine->NetDriverDefinitions;
        int n = defs.Num();
        if (n > 0 && n <= 32) {
            for (int i = 0; i < n; ++i) {
                std::string cls = defs[i].DriverClassName.ToString();
                std::string fb = defs[i].DriverClassNameFallback.ToString();
                if (cls.find("Steam") != std::string::npos && !fb.empty() && fb != "None") {
                    defs[i].DriverClassName = defs[i].DriverClassNameFallback;
                }
            }
        }
    }

    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) {
        ConsoleOverlay::AddOutputLine(L"[warn] UWorld not ready yet.");
        return;
    }

    SDK::APlayerController* pc = SDK::UGameplayStatics::GetPlayerController(world, 0);
    if (_wcsnicmp(cmd.c_str(), L"open ", 5) == 0) {
        std::wstring target = cmd.substr(5);
        while (!target.empty() && target.front() == L' ') target.erase(target.begin());
        if (pc && !target.empty()) {
            // Append ?Name=<SteamPersonaName> when connecting to a server so the host sees the real username instead of "Player"
            if (target.find(L"Name=") == std::wstring::npos && target.find(L"name=") == std::wstring::npos) {
                std::wstring playerName = ResolveLiveClientUsername(pc);
                if (!playerName.empty()) {
                    target += L"?Name=" + playerName;
                }
            }
            Logger::Info("ClientTravel -> %ls", target.c_str());
            ConsoleOverlay::AddOutputLine(L"[client] ClientTravel -> " + target);
            SDK::FString urlFStr(target.c_str());
            SDK::FGuid emptyGuid{};
            pc->ClientTravel(urlFStr, SDK::ETravelType::TRAVEL_Absolute, false, emptyGuid);
            return;
        }
    }

    SDK::FString fcmd(cmd.c_str());
    SDK::UKismetSystemLibrary::ExecuteConsoleCommand(world, fcmd, pc);
    Logger::Info("Executed console command: %ls", cmd.c_str());
}

void ClientRemoveAllWidgets(SDK::UWorld* world) {
    if (!world) return;
    static SDK::UFunction* s_RemoveAll = nullptr;
    static SDK::UObject* s_LayoutCdo = nullptr;
    if (!s_RemoveAll) {
        s_RemoveAll = SDK::UObject::FindObject<SDK::UFunction>("Function UMG.WidgetLayoutLibrary.RemoveAllWidgets");
    }
    if (!s_LayoutCdo) {
        s_LayoutCdo = SDK::UObject::FindObject("WidgetLayoutLibrary /Script/UMG.Default__WidgetLayoutLibrary");
    }
    if (s_RemoveAll && s_LayoutCdo) {
        struct { SDK::UObject* WorldContextObject; } parms{ world };
        s_LayoutCdo->ProcessEvent(s_RemoveAll, &parms);
    }
}

void ClientGetAllWidgetsOfClass(SDK::UWorld* world, SDK::UClass* widgetCls, bool topLevelOnly, std::vector<SDK::UObject*>& out) {
    out.clear();
    if (!world || !widgetCls) return;
    static SDK::UFunction* s_GetAll = nullptr;
    static SDK::UObject* s_BpLibCdo = nullptr;
    if (!s_GetAll) {
        s_GetAll = SDK::UObject::FindObject<SDK::UFunction>("Function UMG.WidgetBlueprintLibrary.GetAllWidgetsOfClass");
    }
    if (!s_BpLibCdo) {
        s_BpLibCdo = SDK::UObject::FindObject("WidgetBlueprintLibrary /Script/UMG.Default__WidgetBlueprintLibrary");
    }
    if (!s_GetAll || !s_BpLibCdo) return;

    struct {
        SDK::UObject* WorldContextObject;
        SDK::TArray<SDK::UObject*> FoundWidgets;
        SDK::UClass* WidgetClass;
        bool TopLevelOnly;
        uint8_t Pad[7];
    } parms{};
    parms.WorldContextObject = world;
    parms.WidgetClass = widgetCls;
    parms.TopLevelOnly = topLevelOnly;
    s_BpLibCdo->ProcessEvent(s_GetAll, &parms);

    int n = parms.FoundWidgets.Num();
    if (n > 0 && n <= 128) {
        for (int i = 0; i < n; ++i) {
            if (parms.FoundWidgets[i]) out.push_back(parms.FoundWidgets[i]);
        }
    }
}

void ClientRemoveWidgetFromParent(SDK::UObject* widget) {
    if (!widget) return;
    static SDK::UFunction* s_RemoveFromParent = nullptr;
    if (!s_RemoveFromParent) {
        s_RemoveFromParent = SDK::UObject::FindObject<SDK::UFunction>("Function UMG.Widget.RemoveFromParent");
    }
    if (s_RemoveFromParent) {
        widget->ProcessEvent(s_RemoveFromParent, nullptr);
    }
}

void ClientRemoveAllWidgetsOfClass(SDK::UWorld* world, const char* className, bool topLevelOnly = true) {
    SDK::UClass* cls = SDK::UObject::FindClass(className);
    if (!cls) return;
    std::vector<SDK::UObject*> widgets;
    ClientGetAllWidgetsOfClass(world, cls, topLevelOnly, widgets);
    for (SDK::UObject* w : widgets) {
        ClientRemoveWidgetFromParent(w);
    }
}

void ClientKeepSingleWidgetOfClass(SDK::UWorld* world, const char* className, SDK::UObject* preferred = nullptr) {
    SDK::UClass* cls = SDK::UObject::FindClass(className);
    if (!cls) return;
    std::vector<SDK::UObject*> widgets;
    ClientGetAllWidgetsOfClass(world, cls, true, widgets);
    if (widgets.size() <= 1) return;

    SDK::UObject* keep = nullptr;
    if (preferred) {
        for (SDK::UObject* w : widgets) {
            if (w == preferred) { keep = w; break; }
        }
    }
    if (!keep) keep = widgets.back();
    for (SDK::UObject* w : widgets) {
        if (w != keep) ClientRemoveWidgetFromParent(w);
    }
}

void ClientEnforceRoleHudAndSyncToys(SDK::UWorld* world, SDK::APlayerController* pc) {
    if (!world || !pc || !pc->AcknowledgedPawn || !pc->AcknowledgedPawn->Class) return;

    std::string pawnCls = pc->AcknowledgedPawn->Class->GetName();
    bool isSpecialist = (pawnCls.find("NetworkCharacter") != std::string::npos);
    bool isHuggy = (pawnCls.find("NetworkHuggy") != std::string::npos);
    bool isMommy = (pawnCls.find("NetworkMommy") != std::string::npos);
    bool isBoxy = (pawnCls.find("NetworkBoxy") != std::string::npos);
    bool isMonster = isHuggy || isMommy || isBoxy;

    bool isMpPc = (pc->Class && pc->Class->GetName().find("BP_MultiplayerPlayerController") != std::string::npos);

    // 1. Strictly remove wrong-role HUD widgets and deduplicate active HUDs (prevents lingering Monster UI / duplicate timer)
    if (isSpecialist) {
        ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_Huggy_HUD.UI_Huggy_HUD_C", true);
        ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_MommyHUD.UI_MommyHUD_C", true);
        ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_BoxyHUD.UI_BoxyHUD_C", true);
        ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_MonsterHUD.UI_MonsterHUD_C", false);
        if (isMpPc) {
            SDK::UObject** monsterHudSlot = reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(pc) + 0x05B8);
            if (*monsterHudSlot) {
                ClientRemoveWidgetFromParent(*monsterHudSlot);
                *monsterHudSlot = nullptr;
            }
            SDK::UObject* crosshair = *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(pc) + 0x0580);
            ClientKeepSingleWidgetOfClass(world, "WidgetBlueprintGeneratedClass UI_SurvivorHUD.UI_SurvivorHUD_C", crosshair);
        }
    } else if (isMonster) {
        ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_SurvivorHUD.UI_SurvivorHUD_C", true);
        if (isMpPc) {
            SDK::UObject** crosshairSlot = reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(pc) + 0x0580);
            if (*crosshairSlot) {
                ClientRemoveWidgetFromParent(*crosshairSlot);
                *crosshairSlot = nullptr;
            }
        }
        if (!isHuggy) ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_Huggy_HUD.UI_Huggy_HUD_C", true);
        if (!isMommy) ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_MommyHUD.UI_MommyHUD_C", true);
        if (!isBoxy)  ClientRemoveAllWidgetsOfClass(world, "WidgetBlueprintGeneratedClass UI_BoxyHUD.UI_BoxyHUD_C", true);

        if (isHuggy) ClientKeepSingleWidgetOfClass(world, "WidgetBlueprintGeneratedClass UI_Huggy_HUD.UI_Huggy_HUD_C");
        if (isMommy) ClientKeepSingleWidgetOfClass(world, "WidgetBlueprintGeneratedClass UI_MommyHUD.UI_MommyHUD_C");
        if (isBoxy)  ClientKeepSingleWidgetOfClass(world, "WidgetBlueprintGeneratedClass UI_BoxyHUD.UI_BoxyHUD_C");
        ClientKeepSingleWidgetOfClass(world, "WidgetBlueprintGeneratedClass UI_MonsterHUD.UI_MonsterHUD_C");
    }

    // 2. Sync Toy Parts (BP_ToyMachine_C::PartsAdded at +0x0440) onto both Monster HUD and Survivor HUD
    if (!isSpecialist && !isMonster) return;

    SDK::UClass* toyMachineCls = SDK::UObject::FindClass("BlueprintGeneratedClass BP_ToyMachine.BP_ToyMachine_C");
    if (!toyMachineCls) return;

    SDK::TArray<SDK::AActor*> machines;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, toyMachineCls, &machines);
    if (machines.Num() <= 0 || !machines[0]) return;

    auto* partsAdded = reinterpret_cast<SDK::TArray<bool>*>(reinterpret_cast<uint8_t*>(machines[0]) + 0x0440);
    int numParts = partsAdded->Num();
    if (!partsAdded->IsValid() || numParts <= 0 || numParts > 16) return;

    uint32_t partsMask = 0;
    for (int i = 0; i < numParts; ++i) {
        if ((*partsAdded)[i]) partsMask |= (1u << i);
    }

    static uint32_t s_LastSyncedMask = 0xFFFFFFFFu;
    static uintptr_t s_LastSyncedHud = 0;

    if (isMonster) {
        SDK::UClass* mHudCls = SDK::UObject::FindClass("WidgetBlueprintGeneratedClass UI_MonsterHUD.UI_MonsterHUD_C");
        SDK::UFunction* fnUpdateToy = SDK::UObject::FindObject<SDK::UFunction>("Function UI_MonsterHUD.UI_MonsterHUD_C.UpdateToyCount");
        if (mHudCls && fnUpdateToy) {
            std::vector<SDK::UObject*> mHuds;
            ClientGetAllWidgetsOfClass(world, mHudCls, false, mHuds);
            if (!mHuds.empty()) {
                uintptr_t hudPtr = reinterpret_cast<uintptr_t>(mHuds.back());
                if (partsMask != s_LastSyncedMask || hudPtr != s_LastSyncedHud) {
                    s_LastSyncedMask = partsMask;
                    s_LastSyncedHud = hudPtr;
                    for (SDK::UObject* hud : mHuds) {
                        struct { SDK::TArray<bool> ToysFound; } parms{};
                        parms.ToysFound = *partsAdded;
                        hud->ProcessEvent(fnUpdateToy, &parms);
                    }
                }
            }
        }
    } else if (isSpecialist) {
        SDK::UClass* sHudCls = SDK::UObject::FindClass("WidgetBlueprintGeneratedClass UI_SurvivorHUD.UI_SurvivorHUD_C");
        SDK::UFunction* fnUpdateToy = SDK::UObject::FindObject<SDK::UFunction>("Function UI_SurvivorHUD.UI_SurvivorHUD_C.UpdateToyPartsUI");
        if (sHudCls && fnUpdateToy) {
            std::vector<SDK::UObject*> sHuds;
            ClientGetAllWidgetsOfClass(world, sHudCls, true, sHuds);
            if (!sHuds.empty()) {
                uintptr_t hudPtr = reinterpret_cast<uintptr_t>(sHuds.back());
                if (partsMask != s_LastSyncedMask || hudPtr != s_LastSyncedHud) {
                    s_LastSyncedMask = partsMask;
                    s_LastSyncedHud = hudPtr;
                    for (SDK::UObject* hud : sHuds) {
                        struct {
                            SDK::TArray<bool> ToysFound;
                            uint8_t Pad[0xB0];
                        } parms{};
                        parms.ToysFound = *partsAdded;
                        hud->ProcessEvent(fnUpdateToy, &parms);
                    }
                }
            }
        }
    }
}

void ClientSyncNameAndCosmetics(SDK::UWorld* world) {
    if (!world) return;
    SDK::APlayerController* pc = SDK::UGameplayStatics::GetPlayerController(world, 0);
    if (!pc) return;

    // 1. Sync player name safely via APlayerController::ServerChangeName (never replace engine FString::Data with C++ heap memory!)
    static bool s_NameSyncedForWorld = false;
    static uintptr_t s_LastWorldPtr = 0;
    uintptr_t curWorldPtr = reinterpret_cast<uintptr_t>(world);
    if (curWorldPtr != s_LastWorldPtr) {
        s_LastWorldPtr = curWorldPtr;
        s_NameSyncedForWorld = false;
    }

    if (!s_NameSyncedForWorld && pc->PlayerState) {
        std::wstring realNameW = ResolveLiveClientUsername(pc);
        if (!realNameW.empty()) {
            std::string cur = pc->PlayerState->PlayerNamePrivate.IsValid()
                                  ? pc->PlayerState->PlayerNamePrivate.ToString()
                                  : "";
            // Convert realNameW to UTF-8 for comparison
            int len8 = WideCharToMultiByte(CP_UTF8, 0, realNameW.c_str(), static_cast<int>(realNameW.size()), nullptr, 0, nullptr, nullptr);
            std::string realName8(len8 > 0 ? static_cast<size_t>(len8) : 0, '\0');
            if (len8 > 0) {
                WideCharToMultiByte(CP_UTF8, 0, realNameW.c_str(), static_cast<int>(realNameW.size()), realName8.data(), len8, nullptr, nullptr);
            }
            if (!realName8.empty() && cur != realName8) {
                SDK::FString nameFStr(realNameW.c_str());
                pc->ServerChangeName(nameFStr);
            }
            s_NameSyncedForWorld = true;
        }
    }

    // 1.5 Override UI_ControlledPlayerStatus::PlayerNameLabel directly so HUD always shows real username (never "Player")
    std::wstring hudNameW = ResolveLiveClientUsername(pc);
    if (!hudNameW.empty() && pc->Class && pc->Class->GetName().find("BP_MultiplayerPlayerController") != std::string::npos) {
        SDK::UObject* crosshair = *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(pc) + 0x0580);
        if (crosshair) {
            SDK::UObject* ctrlStatus = *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(crosshair) + 0x02E8);
            if (ctrlStatus) {
                SDK::UObject* nameLabel = *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(ctrlStatus) + 0x02B8);
                if (nameLabel) {
                    static SDK::UFunction* s_SetText = nullptr;
                    if (!s_SetText) {
                        s_SetText = SDK::UObject::FindObject<SDK::UFunction>("Function UMG.TextBlock.SetText");
                    }
                    if (s_SetText) {
                        SDK::FString nameFStr(hudNameW.c_str());
                        SDK::FText txt = SDK::UKismetTextLibrary::Conv_StringToText(nameFStr);
                        struct { SDK::FText InText; } parms{ txt };
                        nameLabel->ProcessEvent(s_SetText, &parms);
                    }
                }
            }
        }
    }

    // 2. When the local player's pawn changes (e.g. Monster <-> Specialist), clear camera fade and reload cosmetics
    static uintptr_t s_LastPawnPtr = 0;
    uintptr_t curPawnPtr = reinterpret_cast<uintptr_t>(pc->AcknowledgedPawn);
    if (curPawnPtr != 0 && curPawnPtr != s_LastPawnPtr) {
        s_LastPawnPtr = curPawnPtr;
        if (pc->PlayerCameraManager) {
            pc->PlayerCameraManager->StopCameraFade();
        }
        if (pc->AcknowledgedPawn && pc->AcknowledgedPawn->Class &&
            pc->AcknowledgedPawn->Class->GetName().find("NetworkCharacter") != std::string::npos) {
            if (SDK::UFunction* fnLoadCos = SDK::UObject::FindObject<SDK::UFunction>("Function BP_NetworkCharacter.BP_NetworkCharacter_C.NewLoadCosmetics")) {
                pc->AcknowledgedPawn->ProcessEvent(fnLoadCos, nullptr);
            }
        }
    }

    // 3. Enforce single role-matching HUD and keep Toy Parts synced between Specialists and Monsters
    ClientEnforceRoleHudAndSyncToys(world, pc);
}

void ConsoleUnlocker::DispatchProcessEvent(const void* obj, void* func, void* parms) {
    if (func) {
        std::string fname = static_cast<SDK::UFunction*>(func)->GetName();
        if (fname == "PrintString" && parms) {
            const auto* str = reinterpret_cast<const SDK::FString*>(static_cast<const uint8_t*>(parms) + 0x08);
            if (str && str->IsValid()) {
                std::string msg = str->ToString();
                if (!msg.empty()) Logger::Info("[ue-game] %s", msg.c_str());
            }
        } else if (fname == "ClientMessage" && parms) {
            const auto* str = reinterpret_cast<const SDK::FString*>(parms);
            if (str && str->IsValid()) {
                std::string msg = str->ToString();
                if (!msg.empty()) Logger::Info("[ue-msg] %s", msg.c_str());
            }
        } else if (fname == "OnLobbyKicked" ||
                   fname == "CheckForGameServer" ||
                   fname == "ClientWasKicked" ||
                   fname == "KickIdlePlayer" ||
                   fname == "BP_KickPlayer") {
            Logger::Warn("Client blocked kick function: %s", fname.c_str());
            return;
        }
    }

    static std::atomic<bool> inDispatch{ false };
    if (!inDispatch.exchange(true)) {
        std::wstring cmd;
        AcquireSRWLockExclusive(&s_CmdLock);
        if (!s_PendingCommands.empty()) {
            cmd = std::move(s_PendingCommands.front());
            s_PendingCommands.pop();
        }
        ReleaseSRWLockExclusive(&s_CmdLock);

        if (!cmd.empty()) {
            ExecuteCommandOnGameThread(cmd);
        } else {
            static std::atomic<int> tick{ 0 };
            int t = tick.fetch_add(1);
            if (!IsUnlocked() && (t % 120) == 0) {
                UnlockNativeConsoleOnGameThread();
            }
            if ((t % 5) == 0) {
                ClientSyncNameAndCosmetics(SDK::UWorld::GetWorld());
            }
        }
        inDispatch.store(false);
    }

    if (g_OrigProcessEvent) {
        g_OrigProcessEvent(static_cast<const SDK::UObject*>(obj), static_cast<SDK::UFunction*>(func), parms);
    }
}

bool ConsoleUnlocker::InstallProcessEventHook() {
    if (s_HookInstalled.load()) return true;

    uintptr_t peAddr = SDK::InSDKUtils::GetImageBase() + SDK::Offsets::ProcessEvent;
    if (!peAddr) return false;

    auto* target = reinterpret_cast<uint8_t*>(peAddr);
    constexpr size_t kStealLen = 19; // Exact UE4.27 ProcessEvent prologue boundary

    g_PeTrampoline = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_PeTrampoline) return false;

    memcpy(g_PeTrampoline, target, kStealLen);
    g_PeTrampoline[kStealLen + 0] = 0xFF;
    g_PeTrampoline[kStealLen + 1] = 0x25;
    *reinterpret_cast<uint32_t*>(g_PeTrampoline + kStealLen + 2) = 0;
    *reinterpret_cast<uint64_t*>(g_PeTrampoline + kStealLen + 6) = peAddr + kStealLen;
    FlushInstructionCache(GetCurrentProcess(), g_PeTrampoline, 64);

    g_OrigProcessEvent = reinterpret_cast<ProcessEventFn>(g_PeTrampoline);

    uint8_t patch[kStealLen];
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *reinterpret_cast<uint32_t*>(patch + 2) = 0;
    *reinterpret_cast<uint64_t*>(patch + 6) = reinterpret_cast<uint64_t>(&ConsoleUnlocker::DispatchProcessEvent);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, kStealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    memcpy(target, patch, kStealLen);
    FlushInstructionCache(GetCurrentProcess(), target, kStealLen);
    DWORD ignored = 0;
    VirtualProtect(target, kStealLen, oldProt, &ignored);

    s_HookInstalled.store(true);
    Logger::Info("Client ProcessEvent hooked at 0x%llx", static_cast<unsigned long long>(peAddr));
    return true;
}

DWORD WINAPI ConsoleUnlocker::WorkerThread(LPVOID) {
    Logger::Info("NihonClient waiting for Project Playtime UWorld & DX11 swapchain...");

    for (int i = 0; i < 300 && s_Running.load(); ++i) {
        if (SDK::UObject::GObjects && SDK::UObject::GObjects->Num() > 1000 && SDK::UWorld::GetWorld()) {
            break;
        }
        Sleep(100);
    }
    if (!s_Running.load()) return 0;

    // Allow network travel & force IpNetDriver immediately on startup so 'open 127.0.0.1:7777' uses UDP IpNetDriver.
    uintptr_t base = SDK::InSDKUtils::GetImageBase();
    auto* disallow = reinterpret_cast<uint8_t*>(base + kRvaDisallowNetworkTravel);
    if (disallow && *disallow != 0) *disallow = 0;

    if (SDK::UEngine* engine = SDK::UEngine::GetEngine()) {
        auto& defs = engine->NetDriverDefinitions;
        int n = defs.Num();
        if (n > 0 && n <= 32) {
            for (int i = 0; i < n; ++i) {
                std::string cls = defs[i].DriverClassName.ToString();
                std::string fb = defs[i].DriverClassNameFallback.ToString();
                if (cls.find("Steam") != std::string::npos && !fb.empty() && fb != "None") {
                    Logger::Info("Client NetDriver[%d] '%s': %s -> %s",
                                 i, defs[i].DefName.ToString().c_str(), cls.c_str(), fb.c_str());
                    defs[i].DriverClassName = defs[i].DriverClassNameFallback;
                }
            }
        }
    }
    EnsureClientIpNetConnectionClass();
    InstallClientIpSocketSubsystemHook();

    if (InstallClientDetour(base + kRvaBroadcastTravelFailure, 18,
                            reinterpret_cast<void*>(&HookedClientTravelFailure),
                            &g_TravelFailTrampoline,
                            reinterpret_cast<void**>(&g_OrigBroadcastTravelFailure))) {
        Logger::Info("Client BroadcastTravelFailure hooked at 0x%llx",
                     static_cast<unsigned long long>(base + kRvaBroadcastTravelFailure));
    }
    if (InstallClientDetour(base + kRvaBroadcastNetworkFailure, 19,
                            reinterpret_cast<void*>(&HookedClientNetworkFailure),
                            &g_NetFailTrampoline,
                            reinterpret_cast<void**>(&g_OrigBroadcastNetworkFailure))) {
        Logger::Info("Client BroadcastNetworkFailure hooked at 0x%llx",
                     static_cast<unsigned long long>(base + kRvaBroadcastNetworkFailure));
    }

    InstallProcessEventHook();

    for (int i = 0; i < 60 && s_Running.load(); ++i) {
        if (ConsoleOverlay::InstallDX11Hook()) {
            Logger::Info("DX11 ConsoleOverlay hook installed (press %ls to toggle)", s_Config.ConsoleKey.c_str());
            break;
        }
        Sleep(250);
    }

    return 0;
}

} // namespace NihonConsole

#include "GameServer.h"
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
#include "SDK/AssetRegistry_structs.hpp"
#include "SDK/AssetRegistry_classes.hpp"

#include <atomic>
#include <cstring>
#include <fstream>
#include <mutex>
#include <queue>
#include <string>
#include <vector>

namespace NihonGS {

namespace {

// Verified RVAs for Playtime_Multiplayer-Win64-Shipping.exe (UE 4.27.2-CL-18319896)
constexpr uintptr_t kRvaWorldListen             = 0x0310FEA0; // bool UWorld::Listen(FURL& InURL)
constexpr uintptr_t kRvaWorldGetNetMode         = 0x0310F910; // ENetMode UWorld::InternalGetNetMode()
constexpr uintptr_t kRvaNetDriverInitBase       = 0x02E18C60; // bool UNetDriver::InitBase(bool, FNetworkNotify*, const FURL&, bool, FString&)
constexpr uintptr_t kRvaIpGetSocketSubsystem    = 0x008A2790; // ISocketSubsystem* UIpNetDriver::GetSocketSubsystem() (26 bytes)
constexpr uintptr_t kRvaRegenZoneBeginPlay      = 0x011FE3C0; // void URegenZone::BeginPlay() (derefs LocalPlayers[0] without null check)
constexpr uintptr_t kRvaSocketSubsystemGet      = 0x01842ED0; // ISocketSubsystem* ISocketSubsystem::Get(const FName&)
constexpr uintptr_t kRvaBroadcastNetworkFailure = 0x030AA250; // void UEngine::BroadcastNetworkFailure(UWorld*, UNetDriver*, ENetworkFailure::Type, const FString&)
constexpr uintptr_t kRvaBroadcastTravelFailure  = 0x030AA330; // void UEngine::BroadcastTravelFailure(UWorld*, ETravelFailure::Type, const FString&)
constexpr uintptr_t kRvaGIsClient               = 0x04FD8379; // bool GIsClient
constexpr uintptr_t kRvaGIsServer               = 0x04FD837A; // bool GIsServer
constexpr uintptr_t kRvaDisallowNetworkTravel   = 0x05182C90; // bool GDisallowNetworkTravel

ServerSettings g_Settings{};
GameCatalog g_Catalog{};
std::atomic<int> g_State{ static_cast<int>(ServerState::Initializing) };
std::atomic<bool> g_SdkReady{ false };
std::atomic<bool> g_Running{ false };
std::atomic<bool> g_Listening{ false };
std::atomic<bool> g_MatchRequested{ false };
std::atomic<bool> g_AllowReturnToMenu{ false };

std::mutex g_CmdMutex;
std::queue<std::wstring> g_PendingCmds;
std::wstring g_PendingOpenLevelMap;
std::wstring g_PendingOpenLevelOpts;
std::atomic<bool> g_HasPendingOpenLevel{ false };
std::atomic<bool> g_HasPendingForceStart{ false };
std::atomic<bool> g_MatchTimersStarted{ false };
std::atomic<int> g_PendingRoleAssign{ 0 }; // 0 = none, 1 = Specialist, 2 = Monster
std::atomic<uintptr_t> g_PendingSingleRolePs{ 0 };
std::atomic<int> g_PendingSingleRoleMode{ 0 }; // 0 = none, 1 = Specialist, 2 = Monster
std::atomic<uint64_t> g_AutoForceStartAtMs{ 0 };
std::atomic<uint64_t> g_EnsurePawnAtMs{ 0 };

using ProcessEventFn = void(*)(const SDK::UObject*, SDK::UFunction*, void*);
ProcessEventFn g_OrigProcessEvent = nullptr;
std::atomic<bool> g_PeHooked{ false };
std::atomic<bool> g_InPeHook{ false };
uint8_t* g_PeTrampoline = nullptr;

using WorldListenFn = bool(*)(SDK::UWorld*, void*);
WorldListenFn g_OrigWorldListen = nullptr;
std::atomic<bool> g_ListenHooked{ false };
uint8_t* g_ListenTrampoline = nullptr;

using WorldGetNetModeFn = int(*)(SDK::UWorld*);
WorldGetNetModeFn g_OrigWorldGetNetMode = nullptr;
std::atomic<bool> g_GetNetModeHooked{ false };
uint8_t* g_GetNetModeTrampoline = nullptr;

using NetDriverInitBaseFn = bool(*)(SDK::UNetDriver*, bool, void*, const void*, bool, SDK::FString*);
NetDriverInitBaseFn g_OrigNetDriverInitBase = nullptr;
std::atomic<bool> g_NetDriverInitBaseHooked{ false };
uint8_t* g_NetDriverInitBaseTrampoline = nullptr;

using RegenZoneBeginPlayFn = void(*)(void*);
RegenZoneBeginPlayFn g_OrigRegenZoneBeginPlay = nullptr;
std::atomic<bool> g_RegenZoneHooked{ false };
uint8_t* g_RegenZoneTrampoline = nullptr;

void HookedRegenZoneBeginPlay(void* self) {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world || !world->OwningGameInstance || world->OwningGameInstance->LocalPlayers.Num() == 0) {
        return; // Dedicated server has no ULocalPlayer; skip client-only ULeadershipRegenSubsystem lookup
    }
    if (g_OrigRegenZoneBeginPlay) {
        g_OrigRegenZoneBeginPlay(self);
    }
}

using BroadcastTravelFailureFn = void(*)(SDK::UEngine*, SDK::UWorld*, uint8_t, const SDK::FString*);
BroadcastTravelFailureFn g_OrigBroadcastTravelFailure = nullptr;
std::atomic<bool> g_TravelFailHooked{ false };
uint8_t* g_TravelFailTrampoline = nullptr;

using BroadcastNetworkFailureFn = void(*)(SDK::UEngine*, SDK::UWorld*, SDK::UNetDriver*, uint8_t, const SDK::FString*);
BroadcastNetworkFailureFn g_OrigBroadcastNetworkFailure = nullptr;
std::atomic<bool> g_NetFailHooked{ false };
uint8_t* g_NetFailTrampoline = nullptr;

const char* TravelFailureName(uint8_t code) {
    switch (code) {
    case 0: return "NoLevel";
    case 1: return "LoadMapFailure";
    case 2: return "InvalidURL";
    case 3: return "PackageMissing";
    case 4: return "PackageVersion";
    case 5: return "NoDownload";
    case 6: return "TravelFailure";
    case 7: return "CheatCommands";
    case 8: return "PendingNetGameCreateFailure";
    case 9: return "CloudSaveFailure";
    case 10: return "ServerTravelFailure";
    case 11: return "ClientTravelFailure";
    default: return "Unknown";
    }
}

const char* NetworkFailureName(uint8_t code) {
    switch (code) {
    case 0: return "NetDriverAlreadyExists";
    case 1: return "NetDriverCreateFailure";
    case 2: return "NetDriverListenFailure";
    case 3: return "ConnectionLost";
    case 4: return "ConnectionTimeout";
    case 5: return "FailureReceived";
    case 6: return "OutdatedClient";
    case 7: return "OutdatedServer";
    case 8: return "PendingConnectionFailure";
    case 9: return "NetGuidMismatch";
    case 10: return "NetChecksumMismatch";
    default: return "Unknown";
    }
}

bool InstallInlineDetour(uintptr_t addr, size_t stealLen, void* detour, uint8_t** outTrampoline, void** outOrig) {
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

    if (outTrampoline) *outTrampoline = tramp;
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

void AllowNetworkTravel() {
    auto* disallow = reinterpret_cast<uint8_t*>(SDK::InSDKUtils::GetImageBase() + kRvaDisallowNetworkTravel);
    if (disallow && *disallow != 0) {
        *disallow = 0;
        Logger::Info("Cleared GDisallowNetworkTravel -> 0");
    }
}

void HookedBroadcastTravelFailure(SDK::UEngine* engine, SDK::UWorld* world, uint8_t failureType, const SDK::FString* errorStr) {
    std::string err = (errorStr && errorStr->IsValid()) ? errorStr->ToString() : "";
    std::string wname = world ? world->GetName() : "(null)";
    Logger::Warn("[ue-travel] BroadcastTravelFailure(%s=%u, world=%s, error='%s')",
                 TravelFailureName(failureType), static_cast<unsigned>(failureType), wname.c_str(), err.c_str());

    if ((g_Listening.load() || g_MatchRequested.load()) && !g_AllowReturnToMenu.load()) {
        return;
    }
    if (g_OrigBroadcastTravelFailure) {
        g_OrigBroadcastTravelFailure(engine, world, failureType, errorStr);
    }
}

void HookedBroadcastNetworkFailure(SDK::UEngine* engine, SDK::UWorld* world, SDK::UNetDriver* netDriver, uint8_t failureType, const SDK::FString* errorStr) {
    std::string err = (errorStr && errorStr->IsValid()) ? errorStr->ToString() : "";
    std::string wname = world ? world->GetName() : "(null)";
    std::string ndName = (netDriver && netDriver->Class) ? netDriver->Class->GetName() : "(null)";
    Logger::Warn("[ue-net] BroadcastNetworkFailure(%s=%u, world=%s, netDriver=%s, error='%s')",
                 NetworkFailureName(failureType), static_cast<unsigned>(failureType),
                 wname.c_str(), ndName.c_str(), err.c_str());

    if ((g_Listening.load() || g_MatchRequested.load()) && !g_AllowReturnToMenu.load()) {
        return;
    }
    if (g_OrigBroadcastNetworkFailure) {
        g_OrigBroadcastNetworkFailure(engine, world, netDriver, failureType, errorStr);
    }
}

int HookedWorldGetNetMode(SDK::UWorld* world) {
    if (world && world->NetDriver && g_Listening.load()) {
        return 1; // NM_DedicatedServer (same as Valorant)
    }
    return g_OrigWorldGetNetMode ? g_OrigWorldGetNetMode(world) : 0;
}

void EnsureIpNetConnectionClass(SDK::UNetDriver* driver) {
    if (!driver) return;
    static wchar_t s_IpConnName[] = L"/Script/OnlineSubsystemUtils.IpConnection";
    static SDK::UClass* s_IpConnClass = nullptr;
    if (!s_IpConnClass) {
        s_IpConnClass = SDK::UObject::FindClass("Class OnlineSubsystemUtils.IpConnection");
    }

    std::string clsName = driver->Class ? driver->Class->GetName() : "";
    if (clsName.find("IpNetDriver") != std::string::npos || clsName.find("NetDriver") != std::string::npos) {
        if (!driver->NetConnectionClass && s_IpConnClass) {
            driver->NetConnectionClass = s_IpConnClass;
        }
        std::string curName = driver->NetConnectionClassName.IsValid() ? driver->NetConnectionClassName.ToString() : "";
        if (curName.empty() || curName.find("Steam") != std::string::npos) {
            driver->NetConnectionClassName = SDK::FString(s_IpConnName);
        }
    }
}

bool HookedNetDriverInitBase(SDK::UNetDriver* driver, bool bInitAsClient, void* inNotify, const void* url, bool bReuse, SDK::FString* err) {
    EnsureIpNetConnectionClass(driver);
    // Always allow address/port reuse so rapid restarts never fail bind on 7777
    bool ok = g_OrigNetDriverInitBase ? g_OrigNetDriverInitBase(driver, bInitAsClient, inNotify, url, true, err) : false;
    std::string cls = (driver && driver->Class) ? driver->Class->GetName() : "(null)";
    std::string nc = (driver && driver->NetConnectionClass) ? driver->NetConnectionClass->GetName() : "(null)";
    std::string eStr = (err && err->IsValid()) ? err->ToString() : "";
    Logger::Info("UNetDriver::InitBase(%s, client=%d, NetConn=%s) -> %s (err='%s')",
                 cls.c_str(), bInitAsClient ? 1 : 0, nc.c_str(), ok ? "OK" : "FAILED", eStr.c_str());
    return ok;
}

void* HookedIpGetSocketSubsystem(void* /*self*/) {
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

bool InstallIpSocketSubsystemHook() {
    static std::atomic<bool> s_Hooked{ false };
    if (s_Hooked.exchange(true)) return true;

    uintptr_t addr = SDK::InSDKUtils::GetImageBase() + kRvaIpGetSocketSubsystem;
    auto* target = reinterpret_cast<uint8_t*>(addr);
    // Function at 0x008A2790..0x008A27AA is 26 bytes; write a 14-byte absolute jump directly.
    uint8_t patch[14];
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *reinterpret_cast<uint32_t*>(patch + 2) = 0;
    *reinterpret_cast<uint64_t*>(patch + 6) = reinterpret_cast<uint64_t>(&HookedIpGetSocketSubsystem);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch, sizeof(patch));
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(patch));
    DWORD ignored = 0;
    VirtualProtect(target, sizeof(patch), oldProt, &ignored);

    Logger::Info("UIpNetDriver::GetSocketSubsystem hooked at 0x%llx -> WINDOWS (WinSock2)",
                 static_cast<unsigned long long>(addr));
    return true;
}

void EnableDedicatedServerGlobals(bool dedicated) {
    uintptr_t base = SDK::InSDKUtils::GetImageBase();
    *reinterpret_cast<bool*>(base + kRvaGIsClient) = !dedicated;
    *reinterpret_cast<bool*>(base + kRvaGIsServer) = true;
    Logger::Info("Dedicated server globals set: GIsClient=%d GIsServer=1", dedicated ? 0 : 1);
}

void DestroyAllViewportUI(SDK::UWorld* world) {
    if (!world) return;
    static SDK::UFunction* s_RemoveAllWidgets = nullptr;
    static SDK::UObject* s_WidgetLayoutCdo = nullptr;
    if (!s_RemoveAllWidgets) {
        s_RemoveAllWidgets = SDK::UObject::FindObject<SDK::UFunction>("Function UMG.WidgetLayoutLibrary.RemoveAllWidgets");
    }
    if (!s_WidgetLayoutCdo) {
        s_WidgetLayoutCdo = SDK::UObject::FindObject("WidgetLayoutLibrary /Script/UMG.Default__WidgetLayoutLibrary");
    }
    if (s_RemoveAllWidgets && s_WidgetLayoutCdo) {
        struct { SDK::UObject* WorldContextObject; } parms{ world };
        s_WidgetLayoutCdo->ProcessEvent(s_RemoveAllWidgets, &parms);
    }
}

void StripLocalPlayerAndAudio(SDK::UWorld* world) {
    if (!world) return;

    // 1. Destroy all UMG widgets so the game viewport has zero UI
    DestroyAllViewportUI(world);

    // 2. Remove all LocalPlayers so the dedicated host is never a player in the match
    if (world->OwningGameInstance) {
        auto& lps = world->OwningGameInstance->LocalPlayers;
        int n = lps.Num();
        if (n > 0 && n <= 8) {
            for (int i = n - 1; i >= 0; --i) {
                SDK::ULocalPlayer* lp = lps[i];
                if (lp && lp->PlayerController) {
                    SDK::UGameplayStatics::RemovePlayer(lp->PlayerController, true);
                }
            }
            Logger::Info("Destroyed %d LocalPlayer(s) & viewport UI for dedicated server host", n);
        }
    }

    // 3. Mute audio and disable world rendering so the host window stays completely black
    const wchar_t* cmds[] = { L"au.Volume 0", L"showflag.Rendering 0", L"ShowHUD 0" };
    for (const wchar_t* c : cmds) {
        std::wstring s(c);
        SDK::FString fs(s.c_str());
        SDK::UKismetSystemLibrary::ExecuteConsoleCommand(world, fs, nullptr);
    }
}

void InstallFailureLogHooks() {
    InstallIpSocketSubsystemHook();
    uintptr_t base = SDK::InSDKUtils::GetImageBase();
    if (!g_RegenZoneHooked.load()) {
        // Exact 15-byte prologue: 48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 30
        if (InstallInlineDetour(base + kRvaRegenZoneBeginPlay, 15,
                                reinterpret_cast<void*>(&HookedRegenZoneBeginPlay),
                                &g_RegenZoneTrampoline,
                                reinterpret_cast<void**>(&g_OrigRegenZoneBeginPlay))) {
            g_RegenZoneHooked.store(true);
            Logger::Info("URegenZone::BeginPlay guarded at 0x%llx (dedicated server null-LocalPlayer fix)",
                         static_cast<unsigned long long>(base + kRvaRegenZoneBeginPlay));
        }
    }
    if (!g_NetDriverInitBaseHooked.load()) {
        // Exact 15-byte prologue: 40 53 56 57 41 54 41 57 48 81 ec 80 00 00 00
        if (InstallInlineDetour(base + kRvaNetDriverInitBase, 15,
                                reinterpret_cast<void*>(&HookedNetDriverInitBase),
                                &g_NetDriverInitBaseTrampoline,
                                reinterpret_cast<void**>(&g_OrigNetDriverInitBase))) {
            g_NetDriverInitBaseHooked.store(true);
            Logger::Info("UNetDriver::InitBase hooked at 0x%llx",
                         static_cast<unsigned long long>(base + kRvaNetDriverInitBase));
        }
    }
    if (!g_GetNetModeHooked.load()) {
        // Exact 16-byte prologue: 40 53 48 81 ec 90 00 00 00 48 8b d9 48 8b 49 38
        if (InstallInlineDetour(base + kRvaWorldGetNetMode, 16,
                                reinterpret_cast<void*>(&HookedWorldGetNetMode),
                                &g_GetNetModeTrampoline,
                                reinterpret_cast<void**>(&g_OrigWorldGetNetMode))) {
            g_GetNetModeHooked.store(true);
            Logger::Info("UWorld::InternalGetNetMode hooked at 0x%llx",
                         static_cast<unsigned long long>(base + kRvaWorldGetNetMode));
        }
    }
    if (!g_TravelFailHooked.load()) {
        // Exact 18-byte prologue: 40 56 48 83 ec 30 48 89 6c 24 48 48 8d b1 d8 09 00 00
        if (InstallInlineDetour(base + kRvaBroadcastTravelFailure, 18,
                                reinterpret_cast<void*>(&HookedBroadcastTravelFailure),
                                &g_TravelFailTrampoline,
                                reinterpret_cast<void**>(&g_OrigBroadcastTravelFailure))) {
            g_TravelFailHooked.store(true);
            Logger::Info("UEngine::BroadcastTravelFailure hooked at 0x%llx",
                         static_cast<unsigned long long>(base + kRvaBroadcastTravelFailure));
        }
    }
    if (!g_NetFailHooked.load()) {
        // Exact 19-byte prologue: 4c 8b dc 56 48 83 ec 50 49 89 6b 10 48 8d b1 f0 09 00 00
        if (InstallInlineDetour(base + kRvaBroadcastNetworkFailure, 19,
                                reinterpret_cast<void*>(&HookedBroadcastNetworkFailure),
                                &g_NetFailTrampoline,
                                reinterpret_cast<void**>(&g_OrigBroadcastNetworkFailure))) {
            g_NetFailHooked.store(true);
            Logger::Info("UEngine::BroadcastNetworkFailure hooked at 0x%llx",
                         static_cast<unsigned long long>(base + kRvaBroadcastNetworkFailure));
        }
    }
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

void PopulateCatalog() {
    if (g_Catalog.Populated) return;

    g_Catalog.Maps = {
        { "Playtime Factory",             "/Game/Maps/Artist_Sublevels/Playtime_Factory/PlaytimeFactory_Main", "/Game/Maps/Artist_Sublevels/Playtime_Factory/PlaytimeFactory_Main" },
        { "Theater",                      "/Game/Maps/Artist_Sublevels/Theater/Theater_Main",                  "/Game/Maps/Artist_Sublevels/Theater/Theater_Main" },
        { "Recycle Mill (Destroy-A-Toy)", "/Game/Maps/Artist_Sublevels/Recycle_Mill/0_Main_RecycleMill",       "/Game/Maps/Artist_Sublevels/Recycle_Mill/0_Main_RecycleMill" },
        { "Misfit Pit",                   "/Game/Maps/Artist_Sublevels/Misfit_Pit/0_Main_MisfitPit",           "/Game/Maps/Artist_Sublevels/Misfit_Pit/0_Main_MisfitPit" },
        { "Walkable Lobby",               "/Game/Maps/Map_01_MP_Lobby",                                        "/Game/Maps/Map_01_MP_Lobby" },
        { "MP Lobby",                     "/Game/Maps/MP_Lobby",                                               "/Game/Maps/MP_Lobby" },
        { "Main Menu",                    "/Game/Maps/MP_MainMenu_New",                                        "/Game/Maps/MP_MainMenu_New" },
    };

    g_Catalog.Modes = {
        { "Online Dedicated Match",   "listen", "Online match hosting on UDP port 7777 (IpNetDriver)", 7 },
        { "Private Match",            "listen?bIsPrivate=1", "Private online host on UDP port 7777", 7 },
        { "Solo / Free Roam",         "listen?bSolo=1", "Host map locally for testing", 2 },
    };

    g_Catalog.Populated = true;
}

std::string g_MapDirPrefix = "/Game/Maps/";

std::string EnsureLongMapPath(const std::string& raw) {
    if (raw.empty()) return raw;
    if (raw[0] == '/') return raw;
    // Don't touch IP addresses (e.g. 127.0.0.1:7777)
    if (raw.find(':') != std::string::npos || (raw[0] >= '0' && raw[0] <= '9')) return raw;
    return g_MapDirPrefix + raw;
}

void DetectMapDirFromCurrentWorld(SDK::UWorld* world) {
    if (!world || !world->Outer) return;
    std::string pkg = world->Outer->GetName();
    if (!pkg.empty() && pkg[0] == '/') {
        size_t slash = pkg.find_last_of('/');
        if (slash != std::string::npos) {
            std::string dir = pkg.substr(0, slash + 1);
            if (dir != g_MapDirPrefix) {
                g_MapDirPrefix = dir;
                Logger::Info("Detected map package directory from UWorld: %s (current=%s)",
                             g_MapDirPrefix.c_str(), pkg.c_str());
            }
        }
    }
}

// Replace SteamSocketsNetDriver / SteamNetDriver with IpNetDriver in UEngine::NetDriverDefinitions
// so online UDP hosting on port 7777 works without Steam P2P relay.
void ForceIpNetDriver() {
    SDK::UEngine* engine = SDK::UEngine::GetEngine();
    if (!engine) return;

    auto& defs = engine->NetDriverDefinitions;
    int count = defs.Num();
    if (count <= 0 || count > 32) return;

    for (int i = 0; i < count; ++i) {
        auto& d = defs[i];
        std::string cls = d.DriverClassName.ToString();
        std::string fb = d.DriverClassNameFallback.ToString();
        if (cls.find("Steam") != std::string::npos && !fb.empty() && fb != "None") {
            Logger::Info("NetDriverDefinition[%d] '%s': %s -> %s",
                         i, d.DefName.ToString().c_str(), cls.c_str(), fb.c_str());
            d.DriverClassName = d.DriverClassNameFallback;
        }
    }

    // Also patch Default__IpNetDriver CDO so NetConnectionClassName / NetConnectionClass point to IpConnection
    if (SDK::UObject* cdo = SDK::UObject::FindObject("IpNetDriver /Script/OnlineSubsystemUtils.Default__IpNetDriver")) {
        EnsureIpNetConnectionClass(static_cast<SDK::UNetDriver*>(cdo));
    }
}

std::atomic<bool> g_AssetRegistryScanned{ false };

void DiscoverMapsFromAssetRegistry() {
    if (g_AssetRegistryScanned.exchange(true)) return;

    auto regIface = SDK::UAssetRegistryHelpers::GetAssetRegistry();
    SDK::UObject* regObj = regIface.GetObjectRef();
    if (!regObj) {
        g_AssetRegistryScanned.store(false);
        return;
    }

    auto* reg = static_cast<SDK::UAssetRegistryImpl*>(regObj);
    SDK::TArray<SDK::FAssetData> worldAssets;
    SDK::FString worldStr(L"World");
    SDK::FName worldClass = SDK::UKismetStringLibrary::Conv_StringToName(worldStr);
    if (!reg->GetAssetsByClass(worldClass, &worldAssets, false)) {
        Logger::Warn("AssetRegistry::GetAssetsByClass(World) returned false");
        return;
    }

    int count = worldAssets.Num();
    Logger::Info("AssetRegistry returned %d World (.umap) assets", count);

    std::vector<MapEntry> featured;
    std::vector<MapEntry> lobbiesAndMenus;
    std::vector<MapEntry> extraMaps;

    auto isSublevelArt = [](const std::string& asset, const std::string& pkg) {
        if (pkg.find("/Artist_Sublevels/") == std::string::npos) return false;
        // Keep main persistent maps inside Artist_Sublevels
        if (asset == "PlaytimeFactory_Main" || asset == "Theater_Main" ||
            asset == "0_Main_RecycleMill" || asset == "0_Main_MisfitPit" ||
            asset == "3_Lobby_RecycleMill" || asset == "WuggyHole_Monster") {
            return false;
        }
        return true;
    };

    for (int i = 0; i < count; ++i) {
        std::string fullName = SDK::UAssetRegistryHelpers::GetFullName(worldAssets[i]).ToString();
        std::string pkg = worldAssets[i].PackageName.ToString();
        std::string asset = worldAssets[i].AssetName.ToString();

        if (pkg.empty() || pkg[0] != '/') {
            size_t sp = fullName.find(' ');
            if (sp != std::string::npos) {
                std::string objPath = fullName.substr(sp + 1);
                size_t dot = objPath.find('.');
                pkg = (dot != std::string::npos) ? objPath.substr(0, dot) : objPath;
            }
        }
        if (asset.empty() || asset == "None") {
            size_t sl = pkg.find_last_of('/');
            asset = (sl != std::string::npos) ? pkg.substr(sl + 1) : pkg;
        }

        if (pkg.empty() || pkg[0] != '/' || pkg.rfind("/Engine/", 0) == 0) continue;
        if (isSublevelArt(asset, pkg)) continue;

        if (asset == "PlaytimeFactory_Main") {
            featured.push_back({ "Playtime Factory (PlaytimeFactory_Main)", pkg, pkg });
        } else if (asset == "Theater_Main") {
            featured.push_back({ "Theater (Theater_Main)", pkg, pkg });
        } else if (asset == "0_Main_RecycleMill") {
            featured.push_back({ "Recycle Mill (0_Main_RecycleMill)", pkg, pkg });
        } else if (asset == "0_Main_MisfitPit") {
            featured.push_back({ "Misfit Pit (0_Main_MisfitPit)", pkg, pkg });
        } else if (asset.find("Lobby") != std::string::npos ||
                   asset.find("Tutorial") != std::string::npos ||
                   asset.find("MainMenu") != std::string::npos) {
            lobbiesAndMenus.push_back({ asset, pkg, pkg });
        } else {
            extraMaps.push_back({ asset, pkg, pkg });
        }
    }

    std::vector<MapEntry> combined;
    combined.reserve(featured.size() + lobbiesAndMenus.size() + extraMaps.size());
    for (auto& e : featured) combined.push_back(std::move(e));
    for (auto& e : lobbiesAndMenus) combined.push_back(std::move(e));
    for (auto& e : extraMaps) combined.push_back(std::move(e));

    if (!combined.empty()) {
        g_Catalog.Maps = std::move(combined);
        if (g_Settings.MapIndex >= static_cast<int>(g_Catalog.Maps.size())) {
            g_Settings.MapIndex = 0;
        }
        Logger::Info("Catalog updated with %zu playable/dev /Game/ maps (default=%s)",
                     g_Catalog.Maps.size(), g_Catalog.Maps[0].MapPath.c_str());
    }
}

void SyncMapsFromGameInstance() {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) return;

    DetectMapDirFromCurrentWorld(world);

    // Patch MultiplayerGameInstance_C settings (MinRequiredPlayers = 1, UseMatchmaking = false)
    if (world->OwningGameInstance) {
        auto* gi = reinterpret_cast<uint8_t*>(world->OwningGameInstance);
        std::string giClass = world->OwningGameInstance->Class ? world->OwningGameInstance->Class->GetName() : "";
        if (giClass.find("MultiplayerGameInstance") != std::string::npos) {
            *reinterpret_cast<int32_t*>(gi + 0x0438) = 1;
            *reinterpret_cast<bool*>(gi + 0x04A8) = false;
        }
    }
}

void CallNoArgFn(SDK::UObject* obj, const char* fullFnName) {
    if (!obj) return;
    SDK::UFunction* fn = SDK::UObject::FindObject<SDK::UFunction>(fullFnName);
    if (fn) {
        obj->ProcessEvent(fn, nullptr);
    }
}

SDK::UClass* ResolveMonsterClass() {
    const char* clsPaths[] = {
        "BlueprintGeneratedClass BP_NetworkHuggy.BP_NetworkHuggy_C",
        "BlueprintGeneratedClass BP_NetworkMommy.BP_NetworkMommy_C",
        "BlueprintGeneratedClass BP_NetworkBoxy.BP_NetworkBoxy_C",
    };
    int idx = g_Settings.MonsterType;
    if (idx < 0 || idx > 2) idx = 0;
    SDK::UClass* cls = SDK::UObject::FindClass(clsPaths[idx]);
    if (!cls) {
        for (const char* p : clsPaths) {
            cls = SDK::UObject::FindClass(p);
            if (cls) break;
        }
    }
    return cls;
}

SDK::UClass* ResolveSpecialistClass() {
    return SDK::UObject::FindClass("BlueprintGeneratedClass BP_NetworkCharacter.BP_NetworkCharacter_C");
}

void CollectConnectedPlayerControllers(SDK::UWorld* world, std::vector<SDK::APlayerController*>& outPcs) {
    outPcs.clear();
    if (!world) return;

    // 1. Prefer GM_Escape_C::MP_PlayerControllers (+0x0390)
    if (world->AuthorityGameMode && world->AuthorityGameMode->Class &&
        world->AuthorityGameMode->Class->GetName().find("GM_Escape") != std::string::npos) {
        const auto& pcs = *reinterpret_cast<const SDK::TArray<SDK::APlayerController*>*>(
            reinterpret_cast<const uint8_t*>(world->AuthorityGameMode) + 0x0390);
        int n = pcs.Num();
        if (n > 0 && n <= 64) {
            for (int i = 0; i < n; ++i) {
                if (pcs[i]) outPcs.push_back(pcs[i]);
            }
        }
    }

    // 2. Fallback: gather PlayerController owners from GameState->PlayerArray
    if (outPcs.empty() && world->GameState) {
        const auto& arr = world->GameState->PlayerArray;
        int n = arr.Num();
        if (n > 0 && n <= 64) {
            for (int i = 0; i < n; ++i) {
                SDK::APlayerState* ps = arr[i];
                if (!ps || !ps->Owner) continue;
                if (ps->Owner->IsA(SDK::APlayerController::StaticClass())) {
                    outPcs.push_back(static_cast<SDK::APlayerController*>(ps->Owner));
                }
            }
        }
    }
}

SDK::FTransform GetSafeSpawnTransform(SDK::UWorld* world, int spawnIdx = 0) {
    SDK::FTransform xf{};
    xf.Rotation = { 0.0f, 0.0f, 0.0f, 1.0f };
    xf.Translation = { static_cast<float>(spawnIdx * 110), 0.0f, 250.0f };
    xf.Scale3D = { 1.0f, 1.0f, 1.0f };
    if (!world) return xf;

    SDK::TArray<SDK::AActor*> starts;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::APlayerStart::StaticClass(), &starts);
    int n = starts.Num();
    if (n > 0) {
        int pick = (spawnIdx >= 0) ? (spawnIdx % n) : 0;
        if (starts[pick]) {
            xf = starts[pick]->GetTransform();
            xf.Translation.Z += 40.0f;
            if (n == 1 && spawnIdx > 0) {
                xf.Translation.X += static_cast<float>((spawnIdx % 4) * 110);
                xf.Translation.Y += static_cast<float>((spawnIdx / 4) * 110);
            }
        }
    }
    return xf;
}

SDK::APawn* SafeSpawnAndPossessPawn(SDK::UWorld* world, SDK::APlayerController* pc, SDK::UClass* pawnCls, int spawnIdx = 0) {
    if (!world || !pc || !pawnCls) return nullptr;

    // Destroy existing pawn if it's a different class (e.g. SpectatorPawn)
    if (pc->Pawn) {
        if (pc->Pawn->Class == pawnCls) {
            return pc->Pawn;
        }
        SDK::APawn* oldPawn = pc->Pawn;
        pc->UnPossess();
        oldPawn->K2_DestroyActor();
    }

    SDK::FTransform spawnXf = GetSafeSpawnTransform(world, spawnIdx);
    SDK::AActor* deferred = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
        world, pawnCls, spawnXf,
        SDK::ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn, pc);
    if (!deferred) {
        Logger::Warn("BeginDeferredActorSpawnFromClass failed for %s", pawnCls->GetName().c_str());
        return nullptr;
    }
    SDK::AActor* finished = SDK::UGameplayStatics::FinishSpawningActor(deferred, spawnXf);
    if (!finished || !finished->IsA(SDK::APawn::StaticClass())) {
        Logger::Warn("FinishSpawningActor did not yield an APawn for %s", pawnCls->GetName().c_str());
        return nullptr;
    }

    auto* pawn = static_cast<SDK::APawn*>(finished);
    pc->Possess(pawn);
    Logger::Info("Spawned & possessed %s at (%.1f, %.1f, %.1f) for PC 0x%llx",
                 pawnCls->GetName().c_str(),
                 spawnXf.Translation.X, spawnXf.Translation.Y, spawnXf.Translation.Z,
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pc)));
    return pawn;
}

void ApplySinglePlayerRoleOnGameThread(SDK::UWorld* world, uintptr_t targetPsPtr, bool asMonster) {
    if (!world || !targetPsPtr) return;

    std::vector<SDK::APlayerController*> pcs;
    CollectConnectedPlayerControllers(world, pcs);

    SDK::APlayerController* targetPc = nullptr;
    int pcIdx = 0;
    for (int i = 0; i < static_cast<int>(pcs.size()); ++i) {
        if (pcs[i] && reinterpret_cast<uintptr_t>(pcs[i]->PlayerState) == targetPsPtr) {
            targetPc = pcs[i];
            pcIdx = i;
            break;
        }
    }
    if (!targetPc) {
        Logger::Warn("Single player role assign: PlayerController not found for PS 0x%llx",
                     static_cast<unsigned long long>(targetPsPtr));
        return;
    }

    SDK::UObject* gm = world->AuthorityGameMode;
    SDK::UObject* gs = world->GameState;
    if (targetPc->PlayerState) {
        *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(targetPc->PlayerState) + 0x0320) = asMonster;
    }

    if (asMonster) {
        SDK::UClass* monsterCls = ResolveMonsterClass();
        if (world->AuthorityGameMode && monsterCls) {
            world->AuthorityGameMode->DefaultPawnClass = monsterCls;
        }
        if (SDK::UFunction* fnClearW = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.Client_RemoveAllWidgets")) {
            targetPc->ProcessEvent(fnClearW, nullptr);
        }
        if (gm) {
            if (SDK::UFunction* fnMake = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.MakePlayerMonster")) {
                struct { SDK::APlayerController* PlayerController; } parms{ targetPc };
                gm->ProcessEvent(fnMake, &parms);
            }
        }
        SafeSpawnAndPossessPawn(world, targetPc, monsterCls, pcIdx);
        if (SDK::UFunction* fnCW = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.CreateMonsterWidget")) {
            targetPc->ProcessEvent(fnCW, nullptr);
        } else if (gm) {
            if (SDK::UFunction* fnW = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SpawnMonsterWidget")) {
                struct { SDK::APlayerController* PlayerController; } parms{ targetPc };
                gm->ProcessEvent(fnW, &parms);
            }
        }
        CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.SetupMonsterPlayer");
        CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.Open_Monster_Doors");
        Logger::Info("Assigned player PS=0x%llx as MONSTER (type=%d)",
                     static_cast<unsigned long long>(targetPsPtr), g_Settings.MonsterType);
    } else {
        SDK::UClass* specCls = ResolveSpecialistClass();
        if (world->AuthorityGameMode && specCls) {
            world->AuthorityGameMode->DefaultPawnClass = specCls;
        }
        if (SDK::UFunction* fnClearW = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.Client_RemoveAllWidgets")) {
            targetPc->ProcessEvent(fnClearW, nullptr);
        }
        SafeSpawnAndPossessPawn(world, targetPc, specCls, pcIdx);
        if (gm) {
            if (SDK::UFunction* fnHUD = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SetupPlayerHUD")) {
                struct { SDK::APlayerController* PlayerController; } parms{ targetPc };
                gm->ProcessEvent(fnHUD, &parms);
            }
            if (SDK::UFunction* fnCH = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.CreateCrosshairWidget")) {
                struct { SDK::AController* Controller; } parms{ targetPc };
                gm->ProcessEvent(fnCH, &parms);
            }
        }
        Logger::Info("Assigned player PS=0x%llx as SPECIALIST",
                     static_cast<unsigned long long>(targetPsPtr));
    }
}

void ApplyPlayerRoleOnGameThread(SDK::UWorld* world, bool asMonster) {
    if (!world || !world->GameState) return;

    auto& players = world->GameState->PlayerArray;
    int count = players.Num();
    if (count <= 0 || count > 64) {
        Logger::Warn("Role assign skipped: no connected players in PlayerArray");
        return;
    }

    SDK::UObject* gm = world->AuthorityGameMode;
    SDK::UObject* gs = world->GameState;
    if (gs && gs->Class && gs->Class->GetName().find("GS_Escape") != std::string::npos) {
        auto* gsBytes = reinterpret_cast<uint8_t*>(gs);
        if (!*reinterpret_cast<bool*>(gsBytes + 0x0340)) { // StartedGame
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.StartGame");
            *reinterpret_cast<bool*>(gsBytes + 0x0340) = true;
        }
    }
    std::string gmName = (gm && gm->Class) ? gm->Class->GetName() : "";

    std::vector<SDK::APlayerController*> pcs;
    CollectConnectedPlayerControllers(world, pcs);

    for (int i = 0; i < count; ++i) {
        SDK::APlayerState* ps = players[i];
        if (!ps) continue;
        // APlaytimePlayerState::IsMonster is at +0x0320
        *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(ps) + 0x0320) = asMonster;
    }

    if (asMonster) {
        SDK::UClass* monsterCls = ResolveMonsterClass();
        if (world->AuthorityGameMode && monsterCls) {
            world->AuthorityGameMode->DefaultPawnClass = monsterCls;
        }
        SDK::UFunction* fnMakeMonster = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.MakePlayerMonster");
        SDK::UFunction* fnSpawnMonsterWidget = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SpawnMonsterWidget");
        SDK::UFunction* fnCreateMonsterWidget = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.CreateMonsterWidget");
        SDK::UFunction* fnClearWidgets = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.Client_RemoveAllWidgets");

        for (SDK::APlayerController* pc : pcs) {
            if (!pc) continue;
            if (fnClearWidgets) {
                pc->ProcessEvent(fnClearWidgets, nullptr);
            }
            if (gm && fnMakeMonster) {
                struct { SDK::APlayerController* PlayerController; } parms{ pc };
                gm->ProcessEvent(fnMakeMonster, &parms);
            }
            SafeSpawnAndPossessPawn(world, pc, monsterCls);
            if (fnCreateMonsterWidget) {
                pc->ProcessEvent(fnCreateMonsterWidget, nullptr);
            } else if (gm && fnSpawnMonsterWidget) {
                struct { SDK::APlayerController* PlayerController; } parms{ pc };
                gm->ProcessEvent(fnSpawnMonsterWidget, &parms);
            }
        }
        CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.SetupMonsterPlayer");
        CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.Open_Monster_Doors");
        Logger::Info("Assigned %zu connected player(s) as MONSTER (type=%d)", pcs.size(), g_Settings.MonsterType);
    } else {
        // Specialist (Survivor) with full GrabPack + hands + Survivor HUD
        SDK::UClass* specCls = ResolveSpecialistClass();
        if (world->AuthorityGameMode && specCls) {
            world->AuthorityGameMode->DefaultPawnClass = specCls;
        }
        if (gm && gmName.find("GM_Escape") != std::string::npos) {
            *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(gm) + 0x0318) = nullptr; // MonsterSelection
            CallNoArgFn(gm, "Function GM_Escape.GM_Escape_C.DenyPlayerMonster");
        }

        SDK::UFunction* fnSetupHUD = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SetupPlayerHUD");
        SDK::UFunction* fnCreateCrosshair = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.CreateCrosshairWidget");
        SDK::UFunction* fnClearWidgets = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.Client_RemoveAllWidgets");

        for (SDK::APlayerController* pc : pcs) {
            if (!pc) continue;
            if (fnClearWidgets) {
                pc->ProcessEvent(fnClearWidgets, nullptr);
            }
            SafeSpawnAndPossessPawn(world, pc, specCls);
            if (gm && fnSetupHUD) {
                struct { SDK::APlayerController* PlayerController; } parms{ pc };
                gm->ProcessEvent(fnSetupHUD, &parms);
            }
            if (gm && fnCreateCrosshair) {
                struct { SDK::AController* Controller; } parms{ pc };
                gm->ProcessEvent(fnCreateCrosshair, &parms);
            }
        }
        Logger::Info("Assigned %zu connected player(s) as SPECIALIST", pcs.size());
    }
}

void SyncPlayerUserFacingNames(SDK::UWorld* world) {
    if (!world || !world->GameState || !world->AuthorityGameMode) return;
    auto& arr = world->GameState->PlayerArray;
    int n = arr.Num();
    if (n <= 0 || n > 64) return;
    for (int i = 0; i < n; ++i) {
        SDK::APlayerState* ps = arr[i];
        if (!ps || !ps->PlayerNamePrivate.IsValid()) continue;
        std::string realName = ps->PlayerNamePrivate.ToString();
        if (realName.empty() || realName == "Player") continue;
        // Safe in-place copy ONLY if UE4's FMallocBinned2 buffer already has capacity (never replace Data pointer!)
        auto* ufn = reinterpret_cast<SDK::TArray<wchar_t>*>(reinterpret_cast<uint8_t*>(ps) + 0x0360);
        std::wstring realW = Utf8ToWide(realName);
        int32_t needed = static_cast<int32_t>(realW.size()) + 1;
        if (ufn->IsValid() && ufn->Max() >= needed) {
            memcpy(const_cast<wchar_t*>(&(*ufn)[0]), realW.c_str(), static_cast<size_t>(needed) * sizeof(wchar_t));
            *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(ufn) + 0x08) = needed;
        }
    }
}

void TickInfiniteMonsterAbilities(SDK::UWorld* world) {
    if (!g_Settings.InfiniteMonsterAbilities || !world) return;

    std::vector<SDK::APlayerController*> pcs;
    CollectConnectedPlayerControllers(world, pcs);
    for (SDK::APlayerController* pc : pcs) {
        if (!pc || !pc->Pawn || !pc->Pawn->Class) continue;
        std::string cls = pc->Pawn->Class->GetName();
        auto* p = reinterpret_cast<uint8_t*>(pc->Pawn);
        if (cls.find("NetworkHuggy") != std::string::npos) {
            *reinterpret_cast<bool*>(p + 0x0715) = true;   // CanChargeHug
            *reinterpret_cast<float*>(p + 0x0788) = 0.05f; // BabyHuggyCooldown
            *reinterpret_cast<bool*>(p + 0x07B1) = false;  // PreventAttack_
            *reinterpret_cast<bool*>(p + 0x07B2) = false;  // PreventFirstAbility_
            *reinterpret_cast<bool*>(p + 0x07B3) = false;  // PreventSecondAbility_
            *reinterpret_cast<bool*>(p + 0x0810) = false;  // PreventSabotage_
        } else if (cls.find("NetworkMommy") != std::string::npos) {
            *reinterpret_cast<bool*>(p + 0x07B4) = true;   // CanWeb
            *reinterpret_cast<float*>(p + 0x08A8) = 0.05f; // GrappleCooldownTime
        } else if (cls.find("NetworkBoxy") != std::string::npos) {
            *reinterpret_cast<float*>(p + 0x071C) = 0.05f; // GrabCooldown
            *reinterpret_cast<float*>(p + 0x0720) = 0.05f; // BarrageCooldown
        }
    }
}

void EnsurePlayersHaveRealPawnOnGameThread() {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world || !g_Listening.load()) return;

    SDK::UObject* gm = world->AuthorityGameMode;
    SDK::UObject* gs = world->GameState;
    if (gs && gs->Class && gs->Class->GetName().find("GS_Escape") != std::string::npos) {
        auto* gsBytes = reinterpret_cast<uint8_t*>(gs);
        if (!*reinterpret_cast<bool*>(gsBytes + 0x0340)) { // StartedGame
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.StartGame");
            *reinterpret_cast<bool*>(gsBytes + 0x0340) = true;
        }
    }
    std::vector<SDK::APlayerController*> pcs;
    CollectConnectedPlayerControllers(world, pcs);
    if (pcs.empty()) return;

    bool wantMonster = (g_Settings.PlayerJoinRole == 2);
    SDK::UClass* wantCls = wantMonster ? ResolveMonsterClass() : ResolveSpecialistClass();
    if (!wantCls) return;

    SDK::UFunction* fnSetupHUD = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SetupPlayerHUD");
    SDK::UFunction* fnCreateCrosshair = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.CreateCrosshairWidget");
    SDK::UFunction* fnSpawnMonsterWidget = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.SpawnMonsterWidget");
    SDK::UFunction* fnCreateMonsterWidget = SDK::UObject::FindObject<SDK::UFunction>("Function BP_MultiplayerPlayerController.BP_MultiplayerPlayerController_C.CreateMonsterWidget");

    for (int pcIdx = 0; pcIdx < static_cast<int>(pcs.size()); ++pcIdx) {
        SDK::APlayerController* pc = pcs[pcIdx];
        if (!pc) continue;
        bool hasRealPawn = pc->Pawn && pc->Pawn->Class &&
                           (pc->Pawn->Class->GetName().find("NetworkCharacter") != std::string::npos ||
                            pc->Pawn->Class->GetName().find("NetworkHuggy") != std::string::npos ||
                            pc->Pawn->Class->GetName().find("NetworkMommy") != std::string::npos ||
                            pc->Pawn->Class->GetName().find("NetworkBoxy") != std::string::npos);
        if (hasRealPawn) continue;

        if (pc->PlayerState) {
            auto* psBytes = reinterpret_cast<uint8_t*>(pc->PlayerState);
            *reinterpret_cast<bool*>(psBytes + 0x03C0) = true; // Ready_
        }
        if (gs && gs->Class && gs->Class->GetName().find("GS_Escape") != std::string::npos) {
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.Multi_RemoveLoadingScreen");
            *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(gs) + 0x03B2) = false;
        }

        // Before spawning a new pawn, check if GM_Escape already spawned an unpossessed pawn of wantCls in the world!
        SDK::APawn* existingUnpossessed = nullptr;
        SDK::TArray<SDK::AActor*> existingActors;
        SDK::UGameplayStatics::GetAllActorsOfClass(world, wantCls, &existingActors);
        for (int i = 0; i < existingActors.Num(); ++i) {
            SDK::AActor* a = existingActors[i];
            if (!a || !a->IsA(SDK::APawn::StaticClass())) continue;
            auto* p = static_cast<SDK::APawn*>(a);
            if (!p->Controller || p->Controller == pc) {
                existingUnpossessed = p;
                break;
            }
        }

        if (existingUnpossessed) {
            if (pc->Pawn && pc->Pawn != existingUnpossessed) {
                SDK::APawn* oldPawn = pc->Pawn;
                pc->UnPossess();
                oldPawn->K2_DestroyActor();
            }
            pc->Possess(existingUnpossessed);
            Logger::Info("Possessed existing %s 0x%llx for PC 0x%llx (prevented duplicate spawn)",
                         wantCls->GetName().c_str(),
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(existingUnpossessed)),
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pc)));
            continue;
        }

        if (world->AuthorityGameMode) {
            world->AuthorityGameMode->DefaultPawnClass = wantCls;
        }
        SafeSpawnAndPossessPawn(world, pc, wantCls, pcIdx);
        if (wantMonster) {
            if (gm && fnSpawnMonsterWidget) {
                struct { SDK::APlayerController* PlayerController; } parms{ pc };
                gm->ProcessEvent(fnSpawnMonsterWidget, &parms);
            }
            if (fnCreateMonsterWidget) {
                pc->ProcessEvent(fnCreateMonsterWidget, nullptr);
            }
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.SetupMonsterPlayer");
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.Open_Monster_Doors");
        } else {
            if (gm && fnSetupHUD) {
                struct { SDK::APlayerController* PlayerController; } parms{ pc };
                gm->ProcessEvent(fnSetupHUD, &parms);
            }
            if (gm && fnCreateCrosshair) {
                struct { SDK::AController* Controller; } parms{ pc };
                gm->ProcessEvent(fnCreateCrosshair, &parms);
            }
        }
    }
}

void ForceStartMatchOnGameThread() {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) return;

    SyncPlayerUserFacingNames(world);

    SDK::UObject* gm = world->AuthorityGameMode;
    SDK::UObject* gs = world->GameState;
    std::string gmName = (gm && gm->Class) ? gm->Class->GetName() : "";
    std::string gsName = (gs && gs->Class) ? gs->Class->GetName() : "";

    if (gm && gmName.find("GM_Escape") != std::string::npos) {
        auto* gmBytes = reinterpret_cast<uint8_t*>(gm);
        *reinterpret_cast<int32_t*>(gmBytes + 0x03C0) = 1;    // MinNumberOfPlayersToStart = 1
        *reinterpret_cast<float*>(gmBytes + 0x0368) = 0.5f;   // AutoStartDelay = 0.5s
        *reinterpret_cast<bool*>(gmBytes + 0x0478) = false;   // Keep intro enabled
        *reinterpret_cast<bool*>(gmBytes + 0x03A1) = true;    // MatchStarted = true
    }

    if (gs && gsName.find("GS_Escape") != std::string::npos) {
        auto* gsBytes = reinterpret_cast<uint8_t*>(gs);
        *reinterpret_cast<bool*>(gsBytes + 0x0388) = false;   // Keep lobby enabled
        *reinterpret_cast<bool*>(gsBytes + 0x03B2) = false;   // LoadingScreenWidget = false
    }

    // Only start match once per match so we never cut off the intro or spawn duplicate pawns/timers
    if (!g_MatchTimersStarted.exchange(true)) {
        std::vector<SDK::APlayerController*> pcs;
        CollectConnectedPlayerControllers(world, pcs);

        for (SDK::APlayerController* pc : pcs) {
            if (!pc) continue;
            if (pc->PlayerState) {
                auto* psBytes = reinterpret_cast<uint8_t*>(pc->PlayerState);
                *reinterpret_cast<bool*>(psBytes + 0x0320) = (g_Settings.PlayerJoinRole == 2); // IsMonster
                *reinterpret_cast<bool*>(psBytes + 0x03C0) = true;                             // Ready_
            }
            if (g_Settings.PlayerJoinRole == 2 && gm) {
                if (SDK::UFunction* fnMake = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.MakePlayerMonster")) {
                    struct { SDK::APlayerController* PlayerController; } parms{ pc };
                    gm->ProcessEvent(fnMake, &parms);
                }
            }
        }
        if (g_Settings.PlayerJoinRole != 2 && gm && gmName.find("GM_Escape") != std::string::npos) {
            *reinterpret_cast<SDK::UObject**>(reinterpret_cast<uint8_t*>(gm) + 0x0318) = nullptr;
        }

        // Call StartMatch + Multi_RemoveLoadingScreen, then PlayIntroSequence ONCE (do NOT also call TryToStartGame,
        // which would trigger a second overlapping intro and fade the camera to black).
        if (gm) {
            CallNoArgFn(gm, "Function Engine.GameMode.StartMatch");
        }
        if (gs && gsName.find("GS_Escape") != std::string::npos) {
            CallNoArgFn(gs, "Function GS_Escape.GS_Escape_C.Multi_RemoveLoadingScreen");
            *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(gs) + 0x03B2) = false;
        }

        bool introPlaying = false;
        if (gm && gmName.find("GM_Escape") != std::string::npos) {
            if (SDK::UFunction* fnIntro = SDK::UObject::FindObject<SDK::UFunction>("Function GM_Escape.GM_Escape_C.PlayIntroSequence")) {
                struct { bool Valid; uint8_t Pad[0x40]; } parms{};
                gm->ProcessEvent(fnIntro, &parms);
                introPlaying = parms.Valid;
                Logger::Info("Triggered GM_Escape::PlayIntroSequence (valid=%d)", introPlaying ? 1 : 0);
            }
        }

        // If intro is playing, OnIntroPlayed will trigger EnsurePlayersHaveRealPawnOnGameThread (with 7s safety fallback).
        // If this map has no intro (valid=0), spawn the real Specialist/Monster pawn immediately (200ms).
        g_EnsurePawnAtMs.store(GetTickCount64() + (introPlaying ? 7000 : 200));
    }

    Logger::Info("Force-started match (gm=%s, gs=%s, role=%d)",
                 gmName.c_str(), gsName.c_str(), g_Settings.PlayerJoinRole);
}

void PatchActiveGameMode() {
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world || !world->AuthorityGameMode) return;

    std::string gmName = world->AuthorityGameMode->Class ? world->AuthorityGameMode->Class->GetName() : "";
    if (gmName.find("GM_Escape") != std::string::npos) {
        auto* gm = reinterpret_cast<uint8_t*>(world->AuthorityGameMode);
        int32_t* minPlayers = reinterpret_cast<int32_t*>(gm + 0x03C0);
        if (*minPlayers > 1) {
            *minPlayers = 1;
            Logger::Info("Patched GM_Escape MinNumberOfPlayersToStart -> 1");
        }
        if (g_Settings.ForceStartMatch) {
            *reinterpret_cast<float*>(gm + 0x0368) = 0.5f;  // AutoStartDelay
            *reinterpret_cast<bool*>(gm + 0x0478) = false;  // Keep intro enabled
            if (world->GameState && world->GameState->Class &&
                world->GameState->Class->GetName().find("GS_Escape") != std::string::npos) {
                *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(world->GameState) + 0x0388) = false; // Keep lobby enabled
            }
        }
    }
}

bool HookedWorldListen(SDK::UWorld* world, void* inURL) {
    ForceIpNetDriver();

    if (inURL) {
        // UE 4.27 FURL::Port is at offset 0x20 (Protocol 0x00, Host 0x10, Port 0x20)
        int32_t* portPtr = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(inURL) + 0x20);
        *portPtr = g_Settings.Port;
    }

    bool ok = g_OrigWorldListen ? g_OrigWorldListen(world, inURL) : false;
    g_Listening.store(ok);
    g_State.store(static_cast<int>(ok ? ServerState::Listening : ServerState::Ready));

    std::string worldName = world ? world->GetName() : "(null)";
    std::string ndName = (world && world->NetDriver && world->NetDriver->Class)
                             ? world->NetDriver->Class->GetName()
                             : "(none)";
    Logger::Info("UWorld::Listen(%s, port=%d) -> %s (NetDriver=%s 0x%llx)",
                 worldName.c_str(), g_Settings.Port, ok ? "OK" : "FAILED",
                 ndName.c_str(),
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(world ? world->NetDriver : nullptr)));
    if (ok) {
        StripLocalPlayerAndAudio(world);
    }
    return ok;
}

bool InstallWorldListenHook() {
    if (g_ListenHooked.load()) return true;

    uintptr_t addr = SDK::InSDKUtils::GetImageBase() + kRvaWorldListen;
    auto* target = reinterpret_cast<uint8_t*>(addr);
    // Verified exact 15-byte prologue: 48 89 5c 24 10 55 56 57 48 8b ec 48 83 ec 50
    constexpr size_t kStealLen = 15;

    g_ListenTrampoline = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_ListenTrampoline) return false;

    memcpy(g_ListenTrampoline, target, kStealLen);
    g_ListenTrampoline[kStealLen + 0] = 0xFF;
    g_ListenTrampoline[kStealLen + 1] = 0x25;
    *reinterpret_cast<uint32_t*>(g_ListenTrampoline + kStealLen + 2) = 0;
    *reinterpret_cast<uint64_t*>(g_ListenTrampoline + kStealLen + 6) = addr + kStealLen;
    FlushInstructionCache(GetCurrentProcess(), g_ListenTrampoline, 64);

    g_OrigWorldListen = reinterpret_cast<WorldListenFn>(g_ListenTrampoline);

    uint8_t patch[kStealLen];
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xFF;
    patch[1] = 0x25;
    *reinterpret_cast<uint32_t*>(patch + 2) = 0;
    *reinterpret_cast<uint64_t*>(patch + 6) = reinterpret_cast<uint64_t>(&HookedWorldListen);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, kStealLen, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch, kStealLen);
    FlushInstructionCache(GetCurrentProcess(), target, kStealLen);
    DWORD ignored = 0;
    VirtualProtect(target, kStealLen, oldProt, &ignored);

    g_ListenHooked.store(true);
    Logger::Info("UWorld::Listen hooked at 0x%llx", static_cast<unsigned long long>(addr));
    return true;
}

void ExecOpenLevelOnGameThread(const std::wstring& mapName, const std::wstring& opts) {
    AllowNetworkTravel();
    ForceIpNetDriver();
    SyncMapsFromGameInstance();

    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) {
        Logger::Warn("OpenLevel skipped: UWorld is null");
        return;
    }

    // Ensure long package path starting with '/' so FURL::FURL accepts it in Shipping builds
    std::wstring resolvedMap = mapName;
    if (!resolvedMap.empty() && resolvedMap[0] != L'/' &&
        resolvedMap.find(L':') == std::wstring::npos &&
        !(resolvedMap[0] >= L'0' && resolvedMap[0] <= L'9')) {
        resolvedMap = Utf8ToWide(g_MapDirPrefix) + resolvedMap;
    }

    // Switch to true dedicated server mode (exact same as Valorant: GIsClient=false, GIsServer=true)
    // and strip LocalPlayer + sound so host is purely a dedicated server.
    EnableDedicatedServerGlobals(true);
    StripLocalPlayerAndAudio(world);

    // Call UGameplayStatics::OpenLevel directly (just like Valorant) so Shipping console restrictions are bypassed.
    // Keep std::wstring buffers alive across the call (SDK::FString does not own/copy buffer).
    SDK::FString mapFStr(resolvedMap.c_str());
    SDK::FName mapFName = SDK::UKismetStringLibrary::Conv_StringToName(mapFStr);
    SDK::FString optsFStr(opts.c_str());
    Logger::Info("Calling UGameplayStatics::OpenLevel(map='%ls', options='%ls')",
                 resolvedMap.c_str(), opts.c_str());
    SDK::UGameplayStatics::OpenLevel(world, mapFName, true, optsFStr);
}

void ExecOnGameThread(const std::wstring& cmd) {
    AllowNetworkTravel();
    ForceIpNetDriver();
    SyncMapsFromGameInstance();
    PatchActiveGameMode();

    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) return;

    SDK::APlayerController* pc = SDK::UGameplayStatics::GetPlayerController(world, 0);
    if (_wcsnicmp(cmd.c_str(), L"open ", 5) == 0) {
        std::wstring target = cmd.substr(5);
        while (!target.empty() && target.front() == L' ') target.erase(target.begin());
        if (pc && !target.empty()) {
            Logger::Info("Calling APlayerController::ClientTravel('%ls')", target.c_str());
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

void LogGameEventFromProcessEvent(const SDK::UObject* obj, const SDK::UFunction* func, void* parms) {
    if (!func) return;
    std::string fname = func->GetName();

    if (fname == "PrintString" && parms) {
        // UKismetSystemLibrary::PrintString(UObject* WorldContextObject [0x00], FString InString [0x08], ...)
        const auto* str = reinterpret_cast<const SDK::FString*>(static_cast<const uint8_t*>(parms) + 0x08);
        if (str && str->IsValid()) {
            std::string msg = str->ToString();
            if (!msg.empty()) {
                Logger::Info("[ue-game] %s", msg.c_str());
            }
        }
    } else if (fname == "ClientMessage" && parms) {
        // APlayerController::ClientMessage(FString S [0x00], ...)
        const auto* str = reinterpret_cast<const SDK::FString*>(parms);
        if (str && str->IsValid()) {
            std::string msg = str->ToString();
            if (!msg.empty()) {
                Logger::Info("[ue-msg] %s", msg.c_str());
            }
        }
    } else if (fname == "K2_PostLogin" || fname == "HandleStartingNewPlayer" || fname == "K2_OnLogout" || fname == "OnIntroPlayed") {
        std::string objName = obj ? obj->GetName() : "(null)";
        Logger::Info("[ue-match] %s::%s", objName.c_str(), fname.c_str());
        if (fname == "HandleStartingNewPlayer" && g_Listening.load() && g_Settings.ForceStartMatch &&
            objName.find("GM_Escape") != std::string::npos) {
            if (!g_MatchTimersStarted.load()) {
                // First player: schedule force-start + intro 1.5s after join so PlayerState finishes replicating
                g_AutoForceStartAtMs.store(GetTickCount64() + 1500);
            } else {
                // 2nd/3rd/4th+ player joining mid-match: spawn them a real Specialist/Monster pawn 1s after join
                g_EnsurePawnAtMs.store(GetTickCount64() + 1000);
            }
        } else if (fname == "OnIntroPlayed" && g_Listening.load() && g_MatchTimersStarted.load()) {
            // Intro finished -> verify player has a real Specialist/Monster pawn 500ms later
            g_EnsurePawnAtMs.store(GetTickCount64() + 500);
        }
    }
}

bool ShouldBlockKickFunction(const SDK::UFunction* func, void* parms) {
    if (!func || (!g_Listening.load() && !g_MatchRequested.load()) || g_AllowReturnToMenu.load())
        return false;

    std::string fname = func->GetName();
    if (fname == "HandleTravelError" || fname == "HandleNetworkError") {
        int code = parms ? static_cast<int>(*reinterpret_cast<uint8_t*>(parms)) : -1;
        Logger::Warn("Blocked %s (code=%d) while hosting", fname.c_str(), code);
        return true;
    }
    if (fname == "OnLobbyKicked" ||
        fname == "CheckForGameServer" ||
        fname == "ClientReturnToMainMenu" ||
        fname == "ClientReturnToMainMenuWithTextReason" ||
        fname == "ReturnToMainMenu" ||
        fname == "CheckIfGameCanContinue" ||
        fname == "ClientWasKicked" ||
        fname == "KickIdlePlayer" ||
        fname == "BP_KickPlayer") {
        Logger::Warn("Blocked host kick function while hosting: %s", fname.c_str());
        return true;
    }
    return false;
}

void HookedProcessEvent(const SDK::UObject* obj, SDK::UFunction* func, void* parms) {
    if (g_Running.load()) {
        if (g_Settings.InfiniteMonsterAbilities && func && parms) {
            std::string fn = func->GetName();
            if (fn == "BeginCooldown" || fn == "Client_Cooldown") {
                *reinterpret_cast<float*>(parms) = 0.05f;
            }
        }
        LogGameEventFromProcessEvent(obj, func, parms);
        if (ShouldBlockKickFunction(func, parms)) {
            return;
        }
    }

    if (g_Running.load() && !g_InPeHook.exchange(true)) {
        if (!g_AssetRegistryScanned.load()) {
            DiscoverMapsFromAssetRegistry();
        }
        if (g_HasPendingOpenLevel.exchange(false)) {
            std::wstring mapName, opts;
            {
                std::lock_guard<std::mutex> lock(g_CmdMutex);
                mapName = std::move(g_PendingOpenLevelMap);
                opts = std::move(g_PendingOpenLevelOpts);
            }
            if (!mapName.empty()) {
                ExecOpenLevelOnGameThread(mapName, opts);
            }
        } else if (g_HasPendingForceStart.exchange(false)) {
            ForceStartMatchOnGameThread();
        } else if (int singleMode = g_PendingSingleRoleMode.exchange(0); singleMode != 0) {
            uintptr_t psPtr = g_PendingSingleRolePs.exchange(0);
            if (psPtr != 0) {
                ApplySinglePlayerRoleOnGameThread(SDK::UWorld::GetWorld(), psPtr, singleMode == 2);
            }
        } else if (int roleReq = g_PendingRoleAssign.exchange(0); roleReq != 0) {
            ApplyPlayerRoleOnGameThread(SDK::UWorld::GetWorld(), roleReq == 2);
        } else {
            uint64_t nowMs = GetTickCount64();
            uint64_t startAt = g_AutoForceStartAtMs.load();
            if (startAt != 0 && nowMs >= startAt) {
                if (g_AutoForceStartAtMs.exchange(0) != 0) {
                    ForceStartMatchOnGameThread();
                }
            }
            uint64_t ensureAt = g_EnsurePawnAtMs.load();
            if (ensureAt != 0 && nowMs >= ensureAt) {
                if (g_EnsurePawnAtMs.exchange(0) != 0) {
                    EnsurePlayersHaveRealPawnOnGameThread();
                }
            }
            std::wstring nextCmd;
            {
                std::lock_guard<std::mutex> lock(g_CmdMutex);
                if (!g_PendingCmds.empty()) {
                    nextCmd = std::move(g_PendingCmds.front());
                    g_PendingCmds.pop();
                }
            }
            if (!nextCmd.empty()) {
                ExecOnGameThread(nextCmd);
            } else if (g_Listening.load()) {
                static std::atomic<int> tickCount{ 0 };
                int t = tickCount.fetch_add(1);
                if ((t % 30) == 0) {
                    TickInfiniteMonsterAbilities(SDK::UWorld::GetWorld());
                }
                if ((t % 120) == 0) {
                    PatchActiveGameMode();
                    SyncPlayerUserFacingNames(SDK::UWorld::GetWorld());
                }
            }
        }
        g_InPeHook.store(false);
    }

    if (g_OrigProcessEvent) {
        g_OrigProcessEvent(obj, func, parms);
    }
}

bool InstallProcessEventHook() {
    if (g_PeHooked.load()) return true;

    uintptr_t peAddr = SDK::InSDKUtils::GetImageBase() + SDK::Offsets::ProcessEvent;
    if (!peAddr) return false;

    auto* target = reinterpret_cast<uint8_t*>(peAddr);
    constexpr size_t kStealLen = 19;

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
    *reinterpret_cast<uint64_t*>(patch + 6) = reinterpret_cast<uint64_t>(&HookedProcessEvent);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, kStealLen, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch, kStealLen);
    FlushInstructionCache(GetCurrentProcess(), target, kStealLen);
    DWORD ignored = 0;
    VirtualProtect(target, kStealLen, oldProt, &ignored);

    g_PeHooked.store(true);
    Logger::Info("ProcessEvent hooked at 0x%llx", static_cast<unsigned long long>(peAddr));
    return true;
}

DWORD WINAPI InitWorker(LPVOID) {
    Logger::Info("Waiting for UE 4.27 GObjects / UWorld...");
    for (int i = 0; i < 300 && g_Running.load(); ++i) {
        if (SDK::UObject::GObjects && SDK::UObject::GObjects->Num() > 1000 && SDK::UWorld::GetWorld()) {
            break;
        }
        Sleep(100);
    }

    if (!g_Running.load()) return 0;

    g_SdkReady.store(true);
    AllowNetworkTravel();
    ForceIpNetDriver();
    SyncMapsFromGameInstance();
    InstallWorldListenHook();
    InstallFailureLogHooks();
    InstallProcessEventHook();
    g_State.store(static_cast<int>(ServerState::Ready));
    Logger::Info("Project Playtime Gameserver ready (GObjects=%d, Port=%d)",
                 GameServer::GetObjectCount(), g_Settings.Port);

    if (g_Settings.AutoStartMap) {
        GameServer::StartMatch();
    }
    return 0;
}

} // namespace

bool GameServer::Init(HMODULE) {
    PopulateCatalog();
    if (g_Running.exchange(true)) return true;

    g_State.store(static_cast<int>(ServerState::Initializing));
    HANDLE t = CreateThread(nullptr, 0, InitWorker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    return true;
}

void GameServer::Shutdown() {
    g_Running.store(false);
    g_Listening.store(false);
    g_MatchRequested.store(false);
}

ServerSettings& GameServer::Settings() { return g_Settings; }
GameCatalog& GameServer::Catalog() { PopulateCatalog(); return g_Catalog; }
ServerState GameServer::State() { return static_cast<ServerState>(g_State.load()); }
bool GameServer::IsSdkReady() { return g_SdkReady.load(); }
bool GameServer::IsClientRole() { return false; }

void GameServer::QueueCommandUtf8(const std::string& cmd) {
    if (cmd.empty()) return;
    std::wstring wide = Utf8ToWide(cmd);
    if (wide.empty()) return;
    std::lock_guard<std::mutex> lock(g_CmdMutex);
    g_PendingCmds.push(std::move(wide));
}

void GameServer::StartMatch() {
    PopulateCatalog();
    g_AllowReturnToMenu.store(false);
    g_MatchRequested.store(true);
    g_MatchTimersStarted.store(false);

    std::string mapName = g_Settings.CustomMap[0] != '\0'
                              ? std::string(g_Settings.CustomMap)
                              : (g_Settings.MapIndex >= 0 && g_Settings.MapIndex < static_cast<int>(g_Catalog.Maps.size())
                                     ? g_Catalog.Maps[g_Settings.MapIndex].MapPath
                                     : std::string("Dev_Map_07"));

    std::string modeOpts = (g_Settings.ModeIndex >= 0 && g_Settings.ModeIndex < static_cast<int>(g_Catalog.Modes.size()))
                               ? g_Catalog.Modes[g_Settings.ModeIndex].Options
                               : std::string("listen");

    g_State.store(static_cast<int>(ServerState::Starting));
    Logger::Info("Starting online match host on port %d: map=%s opts=%s",
                 g_Settings.Port, mapName.c_str(), g_Settings.ListenServer ? modeOpts.c_str() : "(none)");
    {
        std::lock_guard<std::mutex> lock(g_CmdMutex);
        g_PendingOpenLevelMap = Utf8ToWide(mapName);
        g_PendingOpenLevelOpts = g_Settings.ListenServer ? Utf8ToWide(modeOpts) : L"";
    }
    g_HasPendingOpenLevel.store(true);
}

void GameServer::RestartMatch() {
    g_AllowReturnToMenu.store(false);
    Logger::Info("Restarting current match...");
    QueueCommandUtf8("RestartLevel");
}

void GameServer::ReturnToMenu() {
    std::string menuPath = EnsureLongMapPath("MP_MainMenu_New");
    Logger::Info("Returning to Main Menu (%s)...", menuPath.c_str());
    g_AllowReturnToMenu.store(true);
    g_MatchRequested.store(false);
    g_Listening.store(false);
    g_State.store(static_cast<int>(ServerState::Ready));
    QueueCommandUtf8("open " + menuPath);
}

void GameServer::ForceStartMatchNow() {
    Logger::Info("Force Start Match requested (role=%d)...", g_Settings.PlayerJoinRole);
    g_HasPendingForceStart.store(true);
}

void GameServer::SetAllPlayersRole(bool asMonster) {
    g_Settings.PlayerJoinRole = asMonster ? 2 : 1;
    Logger::Info("Setting player role -> %s", asMonster ? "Monster" : "Specialist");
    g_PendingRoleAssign.store(asMonster ? 2 : 1);
}

void GameServer::SetPlayerRole(uintptr_t playerStatePtr, bool asMonster) {
    if (!playerStatePtr) return;
    Logger::Info("Setting single player PS=0x%llx -> %s",
                 static_cast<unsigned long long>(playerStatePtr), asMonster ? "Monster" : "Specialist");
    g_PendingSingleRolePs.store(playerStatePtr);
    g_PendingSingleRoleMode.store(asMonster ? 2 : 1);
}

MatchSnapshot GameServer::GetSnapshot() {
    MatchSnapshot snap{};
    snap.Listening = g_Listening.load();

    if (!g_SdkReady.load()) return snap;

    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!world) return snap;

    snap.CurrentMap = world->GetName();
    snap.InMatch = !snap.CurrentMap.empty() &&
                   snap.CurrentMap.find("MainMenu") == std::string::npos &&
                   snap.CurrentMap.find("Menu") == std::string::npos;

    if (world->NetDriver) {
        snap.Listening = true;
        snap.ConnectionCount = world->NetDriver->ClientConnections.Num();
    }

    if (world->GameState) {
        const auto& arr = world->GameState->PlayerArray;
        int count = arr.Num();
        if (count > 0 && count <= 64) {
            for (int i = 0; i < count; ++i) {
                SDK::APlayerState* ps = arr[i];
                if (!ps) continue;
                PlayerEntry pe{};
                pe.PlayerStatePtr = reinterpret_cast<uintptr_t>(ps);
                pe.Name = ps->PlayerNamePrivate.ToString();
                if (pe.Name.empty()) pe.Name = ps->GetName();
                pe.PlayerId = ps->PlayerID;
                pe.IsBot = ps->bIsABot;
                pe.IsMonster = *reinterpret_cast<const bool*>(reinterpret_cast<const uint8_t*>(ps) + 0x0320);
                snap.Players.push_back(std::move(pe));
            }
        }
    }

    return snap;
}

int GameServer::GetObjectCount() {
    if (!SDK::UObject::GObjects) return 0;
    return SDK::UObject::GObjects->Num();
}

int GameServer::DumpObjects(const std::string& filePath) {
    if (!SDK::UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out) return 0;
    int total = SDK::UObject::GObjects->Num();
    int written = 0;
    for (int i = 0; i < total; ++i) {
        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
        if (!obj) continue;
        out << "[" << i << "] " << obj->GetFullName() << "\n";
        written++;
    }
    Logger::Info("Dumped %d objects to %s", written, filePath.c_str());
    return written;
}

int GameServer::DumpClasses(const std::string& filePath) {
    if (!SDK::UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out) return 0;
    int total = SDK::UObject::GObjects->Num();
    int written = 0;
    for (int i = 0; i < total; ++i) {
        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
        if (!obj || !obj->IsA(SDK::UClass::StaticClass())) continue;
        out << obj->GetFullName() << "\n";
        written++;
    }
    Logger::Info("Dumped %d classes to %s", written, filePath.c_str());
    return written;
}

int GameServer::DumpFunctions(const std::string& filePath) {
    if (!SDK::UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out) return 0;
    int total = SDK::UObject::GObjects->Num();
    int written = 0;
    for (int i = 0; i < total; ++i) {
        SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
        if (!obj || !obj->IsA(SDK::UFunction::StaticClass())) continue;
        out << obj->GetFullName() << "\n";
        written++;
    }
    Logger::Info("Dumped %d functions to %s", written, filePath.c_str());
    return written;
}

} // namespace NihonGS

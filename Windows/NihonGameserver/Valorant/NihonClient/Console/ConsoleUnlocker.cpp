#include <pch.h>
#include "ConsoleUnlocker.h"
#include "ConsoleOverlay.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <memory>
#include <shared_mutex>
#include <unordered_map>
#include <vector>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

// External Ares.Gameserver-main client hooks (compiled into NihonClient; Initters are NOT called)
void InstallWeaponHooks(bool bClient);
void InstallMatchHooks(bool bClient);
void OnClientSetLocation(UObject* Object, const void* Params);
void OnClientDamage(UObject* Handler, const void* Params);
void OnClientKill(const void* Params);
void DrawHitMarker(UObject* Hud);
void DrawRoundBanner(UObject* Hud);
void OnClientWinner(const void* Params);
void OnLobbyHud(UObject* Hud);
bool PrepareLobby();
int GetLobbyStage();
bool OnClientTimer(UObject* Object, const void* Params);
bool OnClientPath(UObject* Object, const void* Params);
void OnBlindEffect(UObject* Effect, const void* Params, bool bStart);
void DrawBlind(UObject* Object);
void OnClientBuy(UObject* Object, const void* Params);
void OnPatchBegin(UObject* Object, bool bClient);
void OnClientEffect(UObject* Manager, const void* Params);
bool IsOwnGunfire(UObject* Manager, UFunction* Function, const void* Params);
bool OnRelayedEffect(UObject* Manager, UFunction* Function, void* Params);
bool IsFriendlyKnife(const void* Params);
void OnTurretAnimation(UObject* Animation);
void OnHeldItem(UObject* Object, const void* Params);

// ---------------------------------------------------------------------------
// Global AresLog & ServerAddress required by Ares.Gameserver-main client modules
// ---------------------------------------------------------------------------
// Default stubs for NihonClient (real implementations live in Nihon/Server/GameServer.cpp)
int Nihon_GetBotCount() { return 3; }
const char* Nihon_GetBotName(int index) {
    static const char* kDef[] = { "Bot Alpha", "Bot Bravo", "Bot Charlie", "Bot Delta", "Bot Echo" };
    return (index >= 0 && index < 5) ? kDef[index] : "Bot";
}
bool Nihon_WorldToMinimapUV(float, float, float&, float&) { return false; }
bool Nihon_MinimapUVToWorld(float, float, float&, float&) { return false; }
void Nihon_SyncBotNamesToBackend() {}
bool Nihon_IsInfiniteCredits() { return false; }
bool Nihon_IsInfiniteAbilities() { return false; }
const char* Nihon_GetBotAgentCode(int) { return "Wushu"; }
bool Nihon_GetBotCustomSpawn(int, float&, float&) { return false; }
bool Nihon_GetBotCustomGoal(int, float&, float&) { return false; }
void Nihon_UpdateBotLivePos(int, float, float, bool) {}

static SRWLOCK g_AddrLock = SRWLOCK_INIT;
static std::wstring g_TargetServerAddress = L"127.0.0.1:7777";
static std::wstring g_BackendPlayerName;
static std::wstring g_BackendPlayerPuuid;
static std::atomic<bool> g_NameSyncedInMatch{ false };
static std::atomic<bool> g_CoreGameSyncNeeded{ false };
static std::atomic<uint64_t> g_PendingPregameTravelAt{ 0 };
static std::atomic<bool> g_MatchFadeInDone{ false };

static std::string ExtractJsonFieldClient(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    size_t end = json.find('"', pos + 1);
    if (end == std::string::npos) return {};
    return json.substr(pos + 1, end - pos - 1);
}

static std::wstring Utf8ToWideClient(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), len);
    return out;
}

static void SetBackendPlayerName(const std::wstring& name, const std::wstring& puuid = L"") {
    AcquireSRWLockExclusive(&g_AddrLock);
    if (!name.empty()) g_BackendPlayerName = name;
    if (!puuid.empty()) g_BackendPlayerPuuid = puuid;
    ReleaseSRWLockExclusive(&g_AddrLock);
}

static std::wstring GetBackendPlayerName() {
    AcquireSRWLockShared(&g_AddrLock);
    std::wstring copy = g_BackendPlayerName;
    ReleaseSRWLockShared(&g_AddrLock);
    return copy;
}

static std::wstring GetBackendPlayerPuuid() {
    AcquireSRWLockShared(&g_AddrLock);
    std::wstring copy = g_BackendPlayerPuuid;
    ReleaseSRWLockShared(&g_AddrLock);
    return copy;
}

void AresLog(const char* Format, ...) {
    char Line[1024];
    va_list Args;
    va_start(Args, Format);
    vsnprintf(Line, sizeof(Line), Format, Args);
    va_end(Args);

    if (strncmp(Line, "[Nihon][", 8) == 0) {
        const char* close = strchr(Line + 8, ']');
        if (close) {
            std::string sub(Line + 8, static_cast<size_t>(close - (Line + 8)));
            for (char& c : sub) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            const char* msg = close + 1;
            while (*msg == ' ') ++msg;
            NihonConsole::Logger::SubInfo(sub.c_str(), "%s", msg);
            return;
        }
    }
    // Suppress legacy Ares internal tags so console matches NihonRedirect logs cleanly
    if (Line[0] == '[') return;
    NihonConsole::Logger::Info("%s", Line);
}

std::wstring ServerAddress() {
    AcquireSRWLockShared(&g_AddrLock);
    std::wstring copy = g_TargetServerAddress;
    std::wstring pname = g_BackendPlayerName;
    ReleaseSRWLockShared(&g_AddrLock);
    if (!pname.empty() && copy.find(L"?Name=") == std::wstring::npos) {
        copy += (copy.find(L'?') == std::wstring::npos ? L"?Name=" : L"&Name=") + pname;
    }
    return copy;
}

static void SetTargetServerAddress(const std::wstring& addr) {
    AcquireSRWLockExclusive(&g_AddrLock);
    g_TargetServerAddress = addr;
    ReleaseSRWLockExclusive(&g_AddrLock);
}

static void FetchBackendMeSync() {
    HINTERNET hSession = WinHttpOpen(L"NihonValorantClient/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return;
    HINTERNET hConn = WinHttpConnect(hSession, L"127.0.0.1", 5595, 0);
    if (hConn) {
        HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", L"/nihon/gs/me", nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                std::string resp;
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    std::string chunk(avail, '\0');
                    DWORD read = 0;
                    if (WinHttpReadData(hReq, chunk.data(), avail, &read) && read > 0)
                        resp.append(chunk.data(), read);
                    else
                        break;
                }
                std::string name = ExtractJsonFieldClient(resp, "name");
                std::string puuid = ExtractJsonFieldClient(resp, "puuid");
                if (!name.empty() || !puuid.empty()) {
                    SetBackendPlayerName(Utf8ToWideClient(name), Utf8ToWideClient(puuid));
                    NihonConsole::Logger::Info("Synced backend username: %s (%s)", name.c_str(), puuid.c_str());
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConn);
    }
    WinHttpCloseHandle(hSession);
}

static void NotifyBackendStartGameserverAsync() {
    g_NameSyncedInMatch.store(false);
    CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        HINTERNET hSession = WinHttpOpen(L"NihonValorantClient/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return 0;
        HINTERNET hConn = WinHttpConnect(hSession, L"127.0.0.1", 5595, 0);
        if (hConn) {
            HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", L"/nihon/gs/start", nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
            if (hReq) {
                const char* body = "{\"map\":\"/Game/Maps/Ascent/Ascent\"}";
                const wchar_t* hdr = L"Content-Type: application/json\r\n";
                if (WinHttpSendRequest(hReq, hdr, (DWORD)-1, (LPVOID)body, (DWORD)strlen(body), (DWORD)strlen(body), 0) &&
                    WinHttpReceiveResponse(hReq, nullptr)) {
                    std::string resp;
                    DWORD avail = 0;
                    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                        std::string chunk(avail, '\0');
                        DWORD read = 0;
                        if (WinHttpReadData(hReq, chunk.data(), avail, &read) && read > 0)
                            resp.append(chunk.data(), read);
                        else
                            break;
                    }
                    std::string name = ExtractJsonFieldClient(resp, "name");
                    std::string puuid = ExtractJsonFieldClient(resp, "puuid");
                    if (!name.empty() || !puuid.empty()) {
                        SetBackendPlayerName(Utf8ToWideClient(name), Utf8ToWideClient(puuid));
                    }
                    g_CoreGameSyncNeeded.store(true);
                }
                WinHttpCloseHandle(hReq);
            }
            WinHttpCloseHandle(hConn);
        }
        WinHttpCloseHandle(hSession);
        return 0;
    }, nullptr, 0, nullptr);
}

namespace NihonConsole {

namespace {

enum class EClientEvent : uint8 {
    Other, SetLocation, Damage, Kill, DrawHud, Winner, LobbyHud, Patch,
    ClientTimer, ClientPath, BlindStart, BlindStop, ClientBuy, Effect,
    TurretAim, HeldItem, KnifeImpact
};

struct FClientEventInfo {
    std::string Name;
    EClientEvent Kind = EClientEvent::Other;
};

static std::shared_mutex g_ClientEventLock;
static std::unordered_map<UFunction*, std::unique_ptr<FClientEventInfo>> g_ClientEvents;
static std::atomic<bool> g_AresClientActive{ false };

static FClientEventInfo& GetClientEventInfo(UFunction* Function) {
    {
        std::shared_lock<std::shared_mutex> Lock(g_ClientEventLock);
        auto It = g_ClientEvents.find(Function);
        if (It != g_ClientEvents.end()) return *It->second;
    }

    auto Info = std::make_unique<FClientEventInfo>();
    Info->Name = Function->GetFullName();
    const std::string& Name = Info->Name;
    auto Has = [&Name](const char* Text) { return Name.find(Text) != std::string::npos; };

    if (Name == "Function ShooterGame.ShooterPlayerController.ServerPurchase")
        Info->Kind = EClientEvent::ClientBuy;
    else if (Has("MeleeAttackStateComponent.MulticastHitImpact"))
        Info->Kind = EClientEvent::KnifeImpact;
    else if (Has(".Patch_") && Has("_C.ReceiveBeginPlay"))
        Info->Kind = EClientEvent::Patch;
    else if (Has("SyncedTimerComponent.MulticastSetNetExpireTime"))
        Info->Kind = EClientEvent::ClientTimer;
    else if (Has("PrecalculatedProjectileMovementComponent.MulticastSetPath"))
        Info->Kind = EClientEvent::ClientPath;
    else if (Has("FXC_") && Has("_Blind") && !Has("Smoke") && !Has("Wall") && Has("_C.StartEffect"))
        Info->Kind = EClientEvent::BlindStart;
    else if (Has("FXC_") && Has("_Blind") && !Has("Smoke") && !Has("Wall") && Has("_C.StopEffect"))
        Info->Kind = EClientEvent::BlindStop;
    else if (Has(".EffectManagerComponent.ClientPlayContinuousEffect") || Has(".EffectManagerComponent.ClientPlayOneShotEffect"))
        Info->Kind = EClientEvent::Effect;
    else if (Has("AB_Killjoy_S0_E_Turret_") && Has("_C.BlueprintUpdateAnimation"))
        Info->Kind = EClientEvent::TurretAim;
    else if (Has("AresInventory.MulticastCurrentEquippableForServerOwnedActors"))
        Info->Kind = EClientEvent::HeldItem;
    else if (Has("PregameHUDV2_C.ReceiveBeginPlay"))
        Info->Kind = EClientEvent::LobbyHud;
    else if (Has("Controller.ClientSetLocation"))
        Info->Kind = EClientEvent::SetLocation;
    else if (Has("DamageableComponent.NotifyDamage_Point"))
        Info->Kind = EClientEvent::Damage;
    else if (Has("ShooterGameState.ClientReceivePlayerKillEvent"))
        Info->Kind = EClientEvent::Kill;
    else if (Has("Controller.ClientOnWinningTeam"))
        Info->Kind = EClientEvent::Winner;
    else if (Has("DrawHUD"))
        Info->Kind = EClientEvent::DrawHud;

    std::unique_lock<std::shared_mutex> Lock(g_ClientEventLock);
    return *g_ClientEvents.try_emplace(Function, std::move(Info)).first->second;
}

} // namespace

static int ParseVirtualKey(const std::wstring& keyName) {
    if (keyName.empty()) return VK_F8;
    std::wstring upper = keyName;
    for (auto& ch : upper) ch = static_cast<wchar_t>(towupper(ch));

    if (upper == L"TILDE" || upper == L"OEM_3" || upper == L"~") return VK_OEM_3;
    if (upper == L"TAB") return VK_TAB;
    if (upper == L"INSERT") return VK_INSERT;
    if (upper == L"HOME") return VK_HOME;
    if (upper == L"END") return VK_END;
    if (upper == L"DELETE") return VK_DELETE;
    if (upper.size() >= 2 && upper[0] == L'F') {
        int fnum = _wtoi(upper.c_str() + 1);
        if (fnum >= 1 && fnum <= 24) return VK_F1 + (fnum - 1);
    }
    if (upper.size() == 1 && upper[0] >= L'A' && upper[0] <= L'Z') {
        return static_cast<int>(upper[0]);
    }
    return VK_F8;
}

ConsoleConfig ConsoleUnlocker::LoadConfig(HMODULE selfModule) {
    ConsoleConfig cfg;
    wchar_t iniPath[MAX_PATH] = {};
    if (GetModuleFileNameW(selfModule, iniPath, MAX_PATH) > 0) {
        std::wstring full(iniPath);
        size_t slash = full.find_last_of(L"\\/");
        if (slash != std::wstring::npos) full.resize(slash + 1);
        full += L"NihonClient.ini";

        wchar_t buf[64] = {};
        if (GetPrivateProfileStringW(L"Console", L"ConsoleKey", L"F8", buf, 64, full.c_str()) > 0) {
            cfg.ConsoleKey = buf;
        }
        if (GetPrivateProfileStringW(L"Console", L"TypeKey", L"None", buf, 64, full.c_str()) > 0) {
            cfg.TypeKey = buf;
        }
    }
    cfg.ConsoleKeyVK = ParseVirtualKey(cfg.ConsoleKey);
    return cfg;
}

bool ConsoleUnlocker::Start(HMODULE selfModule) {
    if (s_Running.exchange(true)) return true;
    s_SelfModule = selfModule;
    ConsoleOverlay::Init();
    s_WorkerThread = CreateThread(nullptr, 0, &ConsoleUnlocker::WorkerThread, nullptr, 0, nullptr);
    return s_WorkerThread != nullptr;
}

void ConsoleUnlocker::Stop() {
    s_Running.store(false);
    ConsoleOverlay::Shutdown();
    if (s_WorkerThread) {
        WaitForSingleObject(s_WorkerThread, 2000);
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
    s_PendingOpenMode.store(mode);
}

static void (*s_SetNetworkErrorStateOG)(void* Driver, uint32 Type, bool bActive) = nullptr;
static void HookedSetNetworkErrorState(void* Driver, uint32 Type, bool bActive) {
    if (!Driver) return;
    if (s_SetNetworkErrorStateOG) {
        s_SetNetworkErrorStateOG(Driver, Type, bActive);
    }
}

void ConsoleUnlocker::PatchClientNetDriverAndCrashFixes() {
    if (s_NetPatched.exchange(true)) return;

    UEngine* engine = UEngine::GetEngine();
    if (engine) {
        auto* netDriverDef = engine->NetDriverDefinitions.Search([](FNetDriverDefinition& Def) {
            return Def.DefName == FName(L"GameNetDriver");
        });
        if (netDriverDef) {
            netDriverDef->DriverClassName = FName(L"/Script/OnlineSubsystemUtils.IpNetDriver");
            Logger::Info("Switched GameNetDriver -> IpNetDriver");
        }
    }

    Hooking::Hook(ImageBase + 0x19C85A0, HookedSetNetworkErrorState, s_SetNetworkErrorStateOG);

    uint8* code = reinterpret_cast<uint8*>(ImageBase + 0x198644E);
    const uint8 expected[] = { 0x48, 0x8B, 0x07 };
    DWORD oldProt = 0;
    if (Memory::IsReadable(code, sizeof(expected)) &&
        std::memcmp(code, expected, sizeof(expected)) == 0 &&
        VirtualProtect(code, 2, PAGE_EXECUTE_READWRITE, &oldProt)) {
        code[0] = 0xEB;
        code[1] = 0x1F;
        VirtualProtect(code, 2, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), code, 2);
        Logger::Info("Applied Valorant client input-pause null-driver fix");
    }

    // Activate Ares client weapon, shop, abilities, HUD, and AgentSelect hooks
    InstallWeaponHooks(true);
    InstallMatchHooks(true);
    g_AresClientActive.store(true);
    Logger::Info("Ares Client runtime hooks activated (AgentSelect + Shop + Abilities + HUD)");
}

bool ConsoleUnlocker::InstallGlobalProcessEventHook() {
    if (s_HookInstalled.exchange(true)) return true;
    Hooking::Hook(ImageBase + Offsets::ProcessEvent, &ConsoleUnlocker::HookedProcessEvent, s_OriginalProcessEvent);
    Logger::Info("Hooked global UObject::ProcessEvent at RVA 0x%X", Offsets::ProcessEvent);
    return true;
}

bool ConsoleUnlocker::UnlockOnGameThread(void* viewportObj) {
    auto* viewport = static_cast<UGameViewportClient*>(viewportObj);
    if (!viewport) return false;

    if (!viewport->ViewportConsole) {
        UClass* consoleClass = UConsole::StaticClass();
        UEngine* engine = UEngine::GetEngine();
        if (engine && engine->ConsoleClass) {
            consoleClass = engine->ConsoleClass;
        }
        if (consoleClass) {
            UObject* spawned = UGameplayStatics::SpawnObject(consoleClass, viewport);
            if (spawned) {
                viewport->ViewportConsole = static_cast<UConsole*>(spawned);
                Logger::Info("Constructed UConsole at 0x%p and attached to ViewportConsole", spawned);
            }
        }
    }

    s_ConsoleObj = viewport->ViewportConsole;

    if (UInputSettings* inputSettings = UInputSettings::GetDefaultObj()) {
        FKey key{};
        key.KeyName = FName(s_Config.ConsoleKey.c_str());
        inputSettings->ConsoleKey = key;
        if (inputSettings->ConsoleKeys.IsValid() && inputSettings->ConsoleKeys.Num() > 0) {
            inputSettings->ConsoleKeys[0] = key;
        }
        Logger::Info("Configured UInputSettings::ConsoleKey = %ls", s_Config.ConsoleKey.c_str());
    }

    return true;
}

void ConsoleUnlocker::ExecuteCommandOnGameThread(const std::wstring& cmd) {
    std::wstring trimmed = cmd;
    while (!trimmed.empty() && iswspace(trimmed.front())) trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && iswspace(trimmed.back())) trimmed.pop_back();
    if (trimmed.empty()) return;

    std::wstring lower = trimmed;
    for (auto& ch : lower) ch = static_cast<wchar_t>(towlower(ch));

    UWorld* world = UWorld::GetWorld();
    if (!world) return;
    APlayerController* pc = UGameplayStatics::GetPlayerController(world, 0);

    if (lower.rfind(L"open ", 0) == 0) {
        std::wstring target = trimmed.substr(5);
        while (!target.empty() && iswspace(target.front())) target.erase(target.begin());
        if (!target.empty()) {
            const bool isLocalMap = (target.find(L'/') != std::wstring::npos);
            if (!isLocalMap) {
                if (target.find(L':') == std::wstring::npos) {
                    target += L":7777";
                }
                SetTargetServerAddress(target);
                NotifyBackendStartGameserverAsync();
                PatchClientNetDriverAndCrashFixes();

                // Smoothly fade out from Main Menu before opening 3D Agent Select (PregameV2)
                if (pc && PrepareLobby()) {
                    g_MatchFadeInDone.store(false);
                    if (pc->PlayerCameraManager) {
                        pc->PlayerCameraManager->StartCameraFade(0.f, 1.f, 0.45f, FLinearColor{ 0.f, 0.f, 0.f, 1.f }, true, true);
                        g_PendingPregameTravelAt.store(GetTickCount64() + 450);
                        Logger::Info("transitioning to agent select -> %ls", target.c_str());
                    } else {
                        Logger::Info("opening agent select -> %ls", target.c_str());
                        pc->ClientTravel(FString(L"/Game/Maps/PregameV2/CharacterSelectPersistentLevel"),
                                         ETravelType::TRAVEL_Absolute, false, FGuid());
                    }
                    return;
                }
            }

            if (pc) {
                Logger::Info("ClientTravel -> %ls", target.c_str());
                pc->ClientTravel(FString(target.c_str()), ETravelType::TRAVEL_Absolute, false, FGuid());
                return;
            }
            trimmed = L"open " + target;
        }
    }

    FString ret = UKismetSystemLibrary::ExecuteConsoleCommandWithRetVal(world, FString(trimmed.c_str()), pc);
    std::string retUtf8 = ret.ToString();
    if (!retUtf8.empty()) {
        std::wstring wret(retUtf8.begin(), retUtf8.end());
        Logger::Info("Executed: %ls -> %ls", trimmed.c_str(), wret.c_str());
        ConsoleOverlay::AddOutputLine(wret);
    } else {
        Logger::Info("Executed: %ls", trimmed.c_str());
    }
}

void* ConsoleUnlocker::HookedProcessEvent(void* obj, void* func, void* parms) {
    if (!s_OriginalProcessEvent) return nullptr;

    // 1. Drain console unlock + queued commands on GameThread (throttled to avoid per-ProcessEvent overhead)
    static ULONGLONG s_LastUpkeepTick = 0;
    const ULONGLONG nowTick = GetTickCount64();
    if ((!s_UnlockDone.load() || nowTick - s_LastUpkeepTick >= 33) && !s_InHook.exchange(true)) {
        s_LastUpkeepTick = nowTick;
        if (!s_UnlockDone.load()) {
            UEngine* engine = UEngine::GetEngine();
            if (engine && engine->GameViewport && UWorld::GetWorld()) {
                if (UnlockOnGameThread(engine->GameViewport)) {
                    s_UnlockDone.store(true);
                    Logger::Info("Valorant UE4 Console ready! Press %ls in-game.", s_Config.ConsoleKey.c_str());
                }
            }
        }

        std::vector<std::wstring> cmds;
        AcquireSRWLockExclusive(&s_CmdLock);
        while (!s_PendingCommands.empty()) {
            cmds.push_back(std::move(s_PendingCommands.front()));
            s_PendingCommands.pop();
        }
        ReleaseSRWLockExclusive(&s_CmdLock);

        for (const auto& cmd : cmds) {
            ExecuteCommandOnGameThread(cmd);
        }

        if (uint64_t travelAt = g_PendingPregameTravelAt.load(); travelAt != 0 && nowTick >= travelAt) {
            g_PendingPregameTravelAt.store(0);
            if (UWorld* w = UWorld::GetWorld()) {
                if (APlayerController* pc = UGameplayStatics::GetPlayerController(w, 0)) {
                    pc->ClientTravel(FString(L"/Game/Maps/PregameV2/CharacterSelectPersistentLevel"),
                                     ETravelType::TRAVEL_Absolute, false, FGuid());
                }
            }
        }

        if (g_AresClientActive.load()) {
            UWorld* w = UWorld::GetWorld();
            static UWorld* s_LastMatchWorld = nullptr;
            if (w && w != s_LastMatchWorld) {
                s_LastMatchWorld = w;
                g_MatchFadeInDone.store(false);
                g_NameSyncedInMatch.store(false);
            }
            if (w && w->NetDriver) {
                APlayerController* pc = UGameplayStatics::GetPlayerController(w, 0);
                if (!g_MatchFadeInDone.load() && pc && pc->PlayerCameraManager) {
                    bool pawnReady = false;
                    if (pc->Pawn && pc->Pawn->IsA(AShooterCharacter::StaticClass())) {
                        FVector loc = pc->Pawn->K2_GetActorLocation();
                        pawnReady = (loc.X * loc.X + loc.Y * loc.Y + loc.Z * loc.Z) > 100.f;
                    }
                    if (!pawnReady) {
                        // Hold black screen until our AShooterCharacter is spawned at a real spawn point
                        pc->PlayerCameraManager->SetManualCameraFade(1.f, FLinearColor{ 0.f, 0.f, 0.f, 1.f }, true);
                    } else {
                        pc->PlayerCameraManager->StartCameraFade(1.f, 0.f, 0.40f, FLinearColor{ 0.f, 0.f, 0.f, 1.f }, true, false);
                        g_MatchFadeInDone.store(true);
                    }
                }
                if (g_CoreGameSyncNeeded.exchange(false)) {
                    if (UCoreGameManager* CGM = UCoreGameManager::GetCoreGameManager(w)) {
                        CGM->HandleLoopStateChange();
                    }
                }
                if (pc && pc->PlayerState && !g_NameSyncedInMatch.load()) {
                    std::wstring bname = GetBackendPlayerName();
                    if (!bname.empty()) {
                        std::string cur = pc->PlayerState->PlayerNamePrivate.ToString();
                        std::string want(bname.begin(), bname.end());
                        if (cur != want) {
                            pc->ServerChangeName(FString(bname.c_str()));
                        }
                        g_NameSyncedInMatch.store(true);
                    }
                }
                static ULONGLONG s_LastPpmSync = 0;
                if (w->GameState && nowTick - s_LastPpmSync >= 500) {
                    s_LastPpmSync = nowTick;
                    if (UPlatformPlayerManager* PPM = UPlatformPlayerManager::GetPlatformPlayerManager(w)) {
                        std::wstring bpuuid = GetBackendPlayerPuuid();
                        for (int32 i = 0; i < w->GameState->PlayerArray.Num(); ++i) {
                            APlayerState* rawPS = w->GameState->PlayerArray[i];
                            if (!rawPS) continue;
                            AShooterPlayerState* PS = rawPS->Cast<AShooterPlayerState>();
                            if (!PS) continue;
                            if (pc && pc->PlayerState == PS && PS->PlatformParticipantInfo.Subject.ToString().empty()) {
                                if (UPlatformPlayer* LocalPP = PPM->GetLocalPlatformPlayer()) {
                                    PS->PlatformParticipantInfo.Subject = LocalPP->GetSubject();
                                    PS->PlatformPlayer = LocalPP;
                                } else if (!bpuuid.empty()) {
                                    PS->PlatformParticipantInfo.Subject = FString(bpuuid.c_str());
                                }
                            }
                            if (!PS->PlatformPlayer && !PS->PlatformParticipantInfo.Subject.ToString().empty()) {
                                PS->PlatformPlayer = PPM->GetPlayerBySubject(PS->PlatformParticipantInfo.Subject);
                            }
                        }
                    }
                }
            }
        }
        s_InHook.store(false);
    }

    // 2. Forward Ares client ProcessEvent hooks once connected/joining a gameserver
    if (g_AresClientActive.load() && func) {
        UObject* uobj = static_cast<UObject*>(obj);
        UFunction* ufunc = static_cast<UFunction*>(func);
        FClientEventInfo& Info = GetClientEventInfo(ufunc);

        switch (Info.Kind) {
        case EClientEvent::ClientBuy:
            OnClientBuy(uobj, parms);
            break;
        case EClientEvent::LobbyHud:
            OnLobbyHud(uobj);
            break;
        case EClientEvent::ClientTimer:
            if (OnClientTimer(uobj, parms)) return nullptr;
            break;
        case EClientEvent::ClientPath:
            if (OnClientPath(uobj, parms)) return nullptr;
            break;
        case EClientEvent::BlindStart:
        case EClientEvent::BlindStop:
            OnBlindEffect(uobj, parms, Info.Kind == EClientEvent::BlindStart);
            break;
        case EClientEvent::Patch: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            OnPatchBegin(uobj, true);
            return Result;
        }
        case EClientEvent::SetLocation: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            OnClientSetLocation(uobj, parms);
            return Result;
        }
        case EClientEvent::Damage: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            OnClientDamage(uobj, parms);
            return Result;
        }
        case EClientEvent::Kill: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            OnClientKill(parms);
            return Result;
        }
        case EClientEvent::DrawHud: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            DrawBlind(uobj);
            DrawHitMarker(uobj);
            DrawRoundBanner(uobj);
            return Result;
        }
        case EClientEvent::Winner:
            OnClientWinner(parms);
            break;
        case EClientEvent::TurretAim: {
            void* Result = s_OriginalProcessEvent(obj, func, parms);
            OnTurretAnimation(uobj);
            return Result;
        }
        case EClientEvent::HeldItem:
            OnHeldItem(uobj, parms);
            return nullptr;
        case EClientEvent::KnifeImpact:
            if (IsFriendlyKnife(parms)) return nullptr;
            break;
        case EClientEvent::Effect:
            if (OnRelayedEffect(uobj, ufunc, parms)) return nullptr;
            if (IsOwnGunfire(uobj, ufunc, parms)) return nullptr;
            OnClientEffect(uobj, parms);
            break;
        default:
            break;
        }
    }

    return s_OriginalProcessEvent(obj, func, parms);
}

DWORD WINAPI ConsoleUnlocker::WorkerThread(LPVOID) {
    Logger::Info("NihonClient Valorant worker started");
    FetchBackendMeSync();
    s_Config = LoadConfig(s_SelfModule);
    Logger::Info("Configured keys: ConsoleKey=%ls (VK=0x%X), TypeKey=%ls",
                 s_Config.ConsoleKey.c_str(), s_Config.ConsoleKeyVK, s_Config.TypeKey.c_str());

    while (s_Running.load()) {
        UEngine* engine = UEngine::GetEngine();
        if (engine && engine->GameViewport && UWorld::GetWorld()) {
            InstallGlobalProcessEventHook();
            break;
        }
        Sleep(250);
    }

    while (s_Running.load()) {
        if (s_UnlockDone.load()) {
            if (ConsoleOverlay::InstallDX11Hook()) {
                Logger::Info("DX11 ConsoleOverlay hook installed");
                break;
            }
        }
        Sleep(250);
    }

    return 0;
}

} // namespace NihonConsole

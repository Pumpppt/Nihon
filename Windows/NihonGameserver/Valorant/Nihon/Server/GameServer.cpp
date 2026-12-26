#include <pch.h>
#include <Headers/Modules/Engine/World.h>
#include "../Core/Logger.h"
#include "GameServer.h"

#include <atomic>
#include <cmath>
#include <fstream>
#include <queue>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

void LoadContentIndex(); // AresInventory.cpp
void Nihon_GiveMaxResourcesNow(); // MatchFlow.cpp

// External Ares.Gameserver-main hooks
void ReceiveNetworkStream(UObject* Object, const void* Params);
void InstallWeaponHooks(bool bClient);
void InstallMatchHooks(bool bClient);
void ReceivePurchase(UObject* Object, const void* Params, bool bSell);
void OnClientSetLocation(UObject* Object, const void* Params);
void OnClientDamage(UObject* Handler, const void* Params);
void OnClientKill(const void* Params);
void DrawHitMarker(UObject* Hud);
void DrawRoundBanner(UObject* Hud);
void OnClientWinner(const void* Params);
void OnLobbyHud(UObject* Hud);
bool PrepareLobby();
bool PrepareMenu();
void TickMenu();
int GetMenuStage();
bool IsMenuShown();
void CloseMenu();
int GetLobbyStage();
bool OnAgentChosen(UObject* Object, const void* Params);
bool OnClientTimer(UObject* Object, const void* Params);
bool OnClientPath(UObject* Object, const void* Params);
void OnBlindEffect(UObject* Effect, const void* Params, bool bStart);
void DrawBlind(UObject* Object);
void OnClientBuy(UObject* Object, const void* Params);
void BeforeMapClick(UObject* Object);
void OnMapClick(UObject* Object, const void* Params);
void OnPatchBegin(UObject* Object, bool bClient);
void OnClientEffect(UObject* Manager, const void* Params);
bool IsOwnGunfire(UObject* Manager, UFunction* Function, const void* Params);
bool OnRelayedEffect(UObject* Manager, UFunction* Function, void* Params);
bool IsFriendlyKnife(const void* Params);
void OnTurretAnimation(UObject* Animation);
void OnHeldItem(UObject* Object, const void* Params);

// ---------------------------------------------------------------------------
// Global AresLog & ServerAddress required by Ares.Gameserver-main modules
// ---------------------------------------------------------------------------
void AresLog(const char* Format, ...) {
    char Line[1024];
    va_list Args;
    va_start(Args, Format);
    vsnprintf(Line, sizeof(Line), Format, Args);
    va_end(Args);

    NihonGS::Logger::RawLine(Line);
}

std::wstring ServerAddress() {
    const auto& cfg = NihonGS::GameServer::Settings();
    std::string host = cfg.ConnectAddress[0] ? std::string(cfg.ConnectAddress) : std::string("127.0.0.1");
    std::wstring addr(host.begin(), host.end());
    if (addr.find(L':') == std::wstring::npos) {
        addr += L":" + std::to_wstring(cfg.Port);
    }
    return addr;
}

static SRWLOCK g_BotLiveLock = SRWLOCK_INIT;
static NihonGS::BotLivePos g_BotLive[5];

static SRWLOCK g_MinimapLock = SRWLOCK_INIT;
static NihonGS::MinimapData g_Minimap;
static std::string g_PendingMinimapCode;
static std::string g_PendingMinimapPath;
static std::atomic<bool> g_HasPendingAction{ false };

bool Nihon_WorldToMinimapUV(float wx, float wy, float& outU, float& outV) {
    AcquireSRWLockShared(&g_MinimapLock);
    const bool ok = g_Minimap.HasTransform;
    float ru = 0.5f, rv = 0.5f;
    if (ok) {
        ru = g_Minimap.U0 + g_Minimap.dUx * wx + g_Minimap.dUy * wy;
        rv = g_Minimap.V0 + g_Minimap.dVx * wx + g_Minimap.dVy * wy;
    }
    ReleaseSRWLockShared(&g_MinimapLock);
    if (!ok) return false;
    // Rotate 90 degrees clockwise to match the rotated minimap display: (ru, rv) -> (1 - rv, ru)
    outU = 1.f - rv;
    outV = ru;
    if (outU < 0.f) outU = 0.f; else if (outU > 1.f) outU = 1.f;
    if (outV < 0.f) outV = 0.f; else if (outV > 1.f) outV = 1.f;
    return true;
}

bool Nihon_MinimapUVToWorld(float u, float v, float& outWx, float& outWy) {
    AcquireSRWLockShared(&g_MinimapLock);
    const bool ok = g_Minimap.HasTransform;
    const float U0 = g_Minimap.U0, dUx = g_Minimap.dUx, dUy = g_Minimap.dUy;
    const float V0 = g_Minimap.V0, dVx = g_Minimap.dVx, dVy = g_Minimap.dVy;
    ReleaseSRWLockShared(&g_MinimapLock);
    if (!ok) return false;
    const float det = dUx * dVy - dUy * dVx;
    if (fabsf(det) < 1e-12f) return false;
    // Inverse of 90 degrees clockwise: (u, v) -> ru = v, rv = 1 - u
    const float ru = v;
    const float rv = 1.f - u;
    const float du = ru - U0;
    const float dv = rv - V0;
    outWx = ( du * dVy - dv * dUy) / det;
    outWy = (-du * dVx + dv * dUx) / det;
    return true;
}

static std::string EscapeJsonStr(const char* s) {
    std::string out;
    if (!s) return out;
    for (const char* p = s; *p; ++p) {
        if (*p == '"' || *p == '\\') out.push_back('\\');
        if ((unsigned char)*p >= 0x20) out.push_back(*p);
    }
    return out;
}

bool Nihon_IsInfiniteCredits() {
    return NihonGS::GameServer::Settings().InfiniteCredits;
}

bool Nihon_IsInfiniteAbilities() {
    return NihonGS::GameServer::Settings().InfiniteAbilities;
}

void Nihon_SyncBotNamesToBackend() {
    const auto& cfg = NihonGS::GameServer::Settings();
    std::string body = "[";
    for (int i = 0; i < 5; ++i) {
        if (i > 0) body += ",";
        body += "\"" + EscapeJsonStr(cfg.Bots[i].Name) + "\"";
    }
    body += "]";
    std::thread([payload = std::move(body)]() {
        HINTERNET hSession = WinHttpOpen(L"NihonGS/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!hSession) return;
        HINTERNET hConnect = WinHttpConnect(hSession, L"127.0.0.1", 5595, 0);
        if (hConnect) {
            HINTERNET hReq = WinHttpOpenRequest(hConnect, L"POST", L"/nihon/gs/botnames", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
            if (hReq) {
                WinHttpSetTimeouts(hReq, 1000, 1000, 1000, 1000);
                const wchar_t* hdr = L"Content-Type: application/json\r\n";
                if (WinHttpSendRequest(hReq, hdr, (DWORD)-1, (LPVOID)payload.data(), (DWORD)payload.size(), (DWORD)payload.size(), 0)) {
                    WinHttpReceiveResponse(hReq, nullptr);
                }
                WinHttpCloseHandle(hReq);
            }
            WinHttpCloseHandle(hConnect);
        }
        WinHttpCloseHandle(hSession);
    }).detach();
}

int Nihon_GetBotCount() {
    int c = NihonGS::GameServer::Settings().BotCount;
    return c < 0 ? 0 : (c > 5 ? 5 : c);
}

const char* Nihon_GetBotName(int index) {
    if (index < 0 || index >= 5) return "Bot";
    const char* n = NihonGS::GameServer::Settings().Bots[index].Name;
    return (n && n[0]) ? n : "Bot";
}

const char* Nihon_GetBotAgentCode(int index) {
    if (index < 0 || index >= 5) return "Wushu";
    const auto& cat = NihonGS::GameServer::Catalog();
    int aidx = NihonGS::GameServer::Settings().Bots[index].AgentIndex;
    if (aidx >= 1 && aidx < (int)cat.Agents.size()) {
        return cat.Agents[aidx].CodeName.c_str();
    }
    return "Wushu";
}

bool Nihon_GetBotCustomSpawn(int index, float& outNormX, float& outNormY) {
    if (index < 0 || index >= 5) return false;
    const auto& b = NihonGS::GameServer::Settings().Bots[index];
    if (!b.CustomSpawn) return false;
    outNormX = b.SpawnNormX;
    outNormY = b.SpawnNormY;
    return true;
}

bool Nihon_GetBotCustomGoal(int index, float& outNormX, float& outNormY) {
    if (index < 0 || index >= 5) return false;
    const auto& b = NihonGS::GameServer::Settings().Bots[index];
    if (!b.CustomGoal) return false;
    outNormX = b.GoalNormX;
    outNormY = b.GoalNormY;
    return true;
}

void Nihon_UpdateBotLivePos(int index, float normX, float normY, bool alive) {
    if (index < 0 || index >= 5) return;
    AcquireSRWLockExclusive(&g_BotLiveLock);
    g_BotLive[index].Active = true;
    g_BotLive[index].Alive = alive;
    g_BotLive[index].NormX = normX;
    g_BotLive[index].NormY = normY;
    ReleaseSRWLockExclusive(&g_BotLiveLock);
}

// ---------------------------------------------------------------------------
// Ares World module (dynamic port + gated on clicking Play in Nihon GUI)
// ---------------------------------------------------------------------------
INIT_MODULE(World);

static std::atomic<bool> g_WorldListening{ false };
static std::atomic<bool> g_MatchRequested{ false };

bool World::Listen(UWorld* _this) {
    if (!g_MatchRequested.load()) {
        return false;
    }

    UEngine::GetEngine()->NetDriverDefinitions.Search([](FNetDriverDefinition& Def) {
        if (Def.DefName == FName(L"GameNetDriver")) {
            Def.DriverClassName = FString(L"/Script/OnlineSubsystemUtils.IpNetDriver");
            return true;
        }
        return false;
    });

    auto CreateNetDriver = (UNetDriver * (*)(UEngine*, UWorld*, FName))(ImageBase + 0x39F3C90);
    auto InitListen = (bool (*)(UNetDriver*, UWorld*, FURL*, bool, FString&))(ImageBase + 0x1451A00);
    auto SetWorld = (void (*)(UNetDriver*, UWorld*))(ImageBase + 0x37038B0);

    auto NetDriverName = FName(L"GameNetDriver");
    auto NetDriver = _this->NetDriver = CreateNetDriver(UEngine::GetEngine(), _this, NetDriverName);

    NetDriver->NetDriverName = NetDriverName;
    NetDriver->World = _this;

    for (auto& Collection : _this->LevelCollections) {
        Collection.NetDriver = NetDriver;
    }

    FURL URL;
    URL.Port = NihonGS::GameServer::Settings().Port;

    FString Err;
    auto ret = InitListen(NetDriver, _this, &URL, false, Err);
    SetWorld(NetDriver, _this);

    g_WorldListening.store(ret);
    AresLog("[Nihon][Server] listening on %s port %d (%s)",
            _this->GetName().c_str(), URL.Port, ret ? "ok" : "failed");
    return ret;
}

static int (*GetNetModeOG)(UWorld* _this);
static int GetNetMode(UWorld* _this) {
    if (_this->NetDriver) {
        return 1; // NM_DedicatedServer
    }
    return GetNetModeOG(_this);
}

void World::Init() {
    Hooking::Hook(ImageBase + 0x3A71D20, GetNetMode, GetNetModeOG);
    Hooking::Rel32Hook(ImageBase + 0x3A04E7E, Listen);
}

// ---------------------------------------------------------------------------
// Internal Server State & GameThread Queue
// ---------------------------------------------------------------------------
namespace {

enum class EEvent : uint8 {
    Other, Skip, Stream, Purchase, Sell, Patch, MapClick, KnifeImpact
};

struct FEventInfo {
    std::string Name;
    EEvent Kind = EEvent::Other;
    std::atomic<int> Count{ 0 };
};

static std::shared_mutex g_EventLock;
static std::unordered_map<UFunction*, std::unique_ptr<FEventInfo>> g_Events;

static SRWLOCK g_ActionLock = SRWLOCK_INIT;
static SRWLOCK g_SnapLock = SRWLOCK_INIT;

enum class PendingActionKind {
    None,
    OpenMap,
    RestartMap,
    ReturnToMenu,
    SetBuyPhase,
    SetInRound,
    NextRound,
    ToggleShop,
    GiveMaxResources
};

static PendingActionKind g_PendingAction = PendingActionKind::None;
static std::wstring g_PendingMapUrl;
static std::queue<std::wstring> g_PendingCommands;

static NihonGS::ServerSettings g_Settings;
static NihonGS::GameCatalog g_Catalog;
static NihonGS::MatchSnapshot g_Snapshot;
static std::atomic<bool> g_SdkReady{ false };
static std::atomic<bool> g_Running{ false };
static std::atomic<bool> g_ServerHooksInstalled{ false };
static std::wstring g_LastOpenedUrl;
static ULONGLONG g_LastSnapTick = 0;
static bool g_ManualShopOpen = true;
static std::wstring Utf8ToWide(const std::string& s);

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), len);
    return out;
}

static void PopulateCatalog() {
    if (g_Catalog.Populated) return;
    g_Catalog.Populated = true;

    g_Catalog.Maps = {
        { "Ascent",       "/Game/Maps/Ascent/Ascent",                               "Ascent" },
        { "Bind",         "/Game/Maps/Duality/Duality",                             "Duality" },
        { "Haven",        "/Game/Maps/Triad/Triad",                                 "Triad" },
        { "Split",        "/Game/Maps/Bonsai/Bonsai",                               "Bonsai" },
        { "The Range",    "/Game/Maps/Poveglia/Range",                              "Poveglia" },
        { "Agent Select", "/Game/Maps/PregameV2/CharacterSelectPersistentLevel",    "PregameV2" },
        { "Main Menu",    "/Game/Maps/Menu/MainMenuV2",                             "MainMenuV2" }
    };

    g_Catalog.Modes = {
        { "Standard (Bomb)", "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",                            "Classic 5v5 plant/defuse Spike mode", 10 },
        { "Spike Rush",      "/Game/GameModes/QuickBomb/QuickBombGameMode.QuickBombGameMode_C",             "Fast-paced 4-round win Spike Rush",   10 },
        { "Deathmatch",      "/Game/GameModes/Deathmatch/DeathmatchGameMode.DeathmatchGameMode_C",          "Free-for-all gunplay warm-up",        10 },
        { "Shooting Range",  "/Game/GameModes/ShootingRange/ShootingRangeGameMode.ShootingRangeGameMode_C", "Practice range mode",                 1 }
    };

    g_Catalog.Agents = {
        { "In-Game Agent Select", "PregameV2", L"",                                                    "3D Lobby" },
        { "Jett",      "Wushu",    L"/Game/Characters/Wushu/Wushu_PC.Wushu_PC_C",                      "Duelist" },
        { "Raze",      "Clay",     L"/Game/Characters/Clay/Clay_PC.Clay_PC_C",                         "Duelist" },
        { "Reyna",     "Vampire",  L"/Game/Characters/Vampire/Vampire_PC.Vampire_PC_C",                "Duelist" },
        { "Phoenix",   "Phoenix",  L"/Game/Characters/Phoenix/Phoenix_PC.Phoenix_PC_C",                "Duelist" },
        { "Sage",      "Thorne",   L"/Game/Characters/Thorne/Thorne_PC.Thorne_PC_C",                   "Sentinel" },
        { "Cypher",    "Gumshoe",  L"/Game/Characters/Gumshoe/Gumshoe_PC.Gumshoe_PC_C",                "Sentinel" },
        { "Killjoy",   "Killjoy",  L"/Game/Characters/Killjoy/Killjoy_PC.Killjoy_PC_C",                "Sentinel" },
        { "Sova",      "Hunter",   L"/Game/Characters/Hunter/Hunter_PC.Hunter_PC_C",                   "Initiator" },
        { "Breach",    "Breach",   L"/Game/Characters/Breach/Breach_PC.Breach_PC_C",                   "Initiator" },
        { "Brimstone", "Sarge",    L"/Game/Characters/Sarge/Sarge_PC.Sarge_PC_C",                      "Controller" },
        { "Omen",      "Wraith",   L"/Game/Characters/Wraith/Wraith_PC.Wraith_PC_C",                   "Controller" },
        { "Viper",     "Pandemic", L"/Game/Characters/Pandemic/Pandemic_PC.Pandemic_PC_C",             "Controller" }
    };
}

static std::wstring BuildTargetMapUrl() {
    if (g_Settings.CustomMap[0] != '\0') {
        return Utf8ToWide(g_Settings.CustomMap);
    }
    std::string mapPath = "/Game/Maps/Ascent/Ascent";
    if (g_Settings.MapIndex >= 0 && g_Settings.MapIndex < (int)g_Catalog.Maps.size()) {
        mapPath = g_Catalog.Maps[g_Settings.MapIndex].MapPath;
    }
    if (mapPath.find("Poveglia/Range") != std::string::npos) {
        mapPath += "?game=/Game/GameModes/ShootingRange/ShootingRangeGameMode.ShootingRangeGameMode_C";
    } else if (g_Settings.ModeIndex > 0 && g_Settings.ModeIndex < (int)g_Catalog.Modes.size() &&
               mapPath.find("MainMenu") == std::string::npos &&
               mapPath.find("Pregame") == std::string::npos) {
        mapPath += "?game=" + g_Catalog.Modes[g_Settings.ModeIndex].ModePath;
    }
    return Utf8ToWide(mapPath);
}

static FEventInfo& GetEventInfo(UFunction* Function) {
    {
        std::shared_lock<std::shared_mutex> Lock(g_EventLock);
        auto It = g_Events.find(Function);
        if (It != g_Events.end()) return *It->second;
    }

    auto Info = std::make_unique<FEventInfo>();
    Info->Name = Function->GetFullName();
    const std::string& Name = Info->Name;
    auto Has = [&Name](const char* Text) { return Name.find(Text) != std::string::npos; };

    if (Has("oordinatedHUDModel.HandlePlayerStateListUpdated"))
        Info->Kind = EEvent::Skip;
    else if (Name == "Function ShooterGame.ShooterCharacter.ServerReceiveNetworkStream")
        Info->Kind = EEvent::Stream;
    else if (Name == "Function ShooterGame.ShooterPlayerController.ServerPurchase")
        Info->Kind = EEvent::Purchase;
    else if (Name == "Function ShooterGame.ShooterPlayerController.ServerSell")
        Info->Kind = EEvent::Sell;
    else if (Has("MeleeAttackStateComponent.MulticastHitImpact"))
        Info->Kind = EEvent::KnifeImpact;
    else if (Has(".Patch_") && Has("_C.ReceiveBeginPlay"))
        Info->Kind = EEvent::Patch;
    else if (Has("MapTargetingStateComponent.ServerValidateMapClick"))
        Info->Kind = EEvent::MapClick;

    std::unique_lock<std::shared_mutex> Lock(g_EventLock);
    return *g_Events.try_emplace(Function, std::move(Info)).first->second;
}

static const char* PhaseToString(EAresGamePhase phase) {
    switch (phase) {
    case EAresGamePhase::RoundStarting:  return "Buy Phase";
    case EAresGamePhase::InRound:        return "In Round";
    case EAresGamePhase::RoundEnding:    return "Round Ending";
    case EAresGamePhase::GameStarted:    return "Game Started";
    case EAresGamePhase::SwitchingTeams: return "Halftime";
    case EAresGamePhase::GameEnded:      return "Game Ended";
    default:                             return "Waiting";
    }
}

static void RefreshSnapshotOnGameThread() {
    const ULONGLONG now = GetTickCount64();
    if (now - g_LastSnapTick < 300) return;
    g_LastSnapTick = now;

    NihonGS::MatchSnapshot snap{};
    UWorld* World = UWorld::GetWorld();
    if (World) {
        snap.CurrentMap = World->GetName();
        snap.Listening = (World->NetDriver != nullptr);
        snap.InMatch = snap.Listening;
        if (World->NetDriver) {
            snap.ConnectionCount = World->NetDriver->ClientConnections.Num();
            for (int32 i = 0; i < World->NetDriver->ClientConnections.Num(); ++i) {
                UNetConnection* Conn = World->NetDriver->ClientConnections[i];
                if (!Conn || !Conn->PlayerController) continue;
                NihonGS::PlayerEntry pe{};
                pe.ControllerPtr = reinterpret_cast<uintptr_t>(Conn->PlayerController);
                pe.Name = Conn->PlayerController->GetName();
                if (auto* PC = Conn->PlayerController->Cast<AShooterPlayerController>()) {
                    if (PC->PlayerState) {
                        std::string psName = PC->PlayerState->PlayerNamePrivate.ToString();
                        if (auto* SPS = PC->PlayerState->Cast<AShooterPlayerState>()) {
                            pe.IsAlive = SPS->SpawnedCharacterState.bIsAlive;
                            if (SPS->PlatformParticipantInfo.Subject.ToString().empty()) {
                                if (UPlatformPlayerManager* PPM = UPlatformPlayerManager::GetPlatformPlayerManager(World)) {
                                    if (UPlatformPlayer* LocalPP = PPM->GetLocalPlatformPlayer()) {
                                        if (PC == UGameplayStatics::GetPlayerController(World, 0)) {
                                            SPS->PlatformParticipantInfo.Subject = LocalPP->GetSubject();
                                            SPS->PlatformPlayer = LocalPP;
                                            SPS->ForceNetUpdate();
                                        }
                                    }
                                }
                            }
                        }
                        if (!psName.empty()) pe.Name = psName;
                    }
                    AActor* pActor = PC->CachedShooterCharacter ? (AActor*)PC->CachedShooterCharacter : (AActor*)PC->Pawn;
                    if (pActor) {
                        pe.Agent = pActor->GetName();
                        const FVector loc = pActor->K2_GetActorLocation();
                        if (Nihon_WorldToMinimapUV(loc.X, loc.Y, pe.NormX, pe.NormY)) {
                            pe.HasPos = true;
                        }
                    }
                }
                snap.Players.push_back(std::move(pe));
            }
        }
        if (World->AuthorityGameMode) {
            if (auto* GM = World->AuthorityGameMode->Cast<AShooterGameMode>()) {
                if (auto* GS = GM->GameState ? GM->GameState->Cast<AShooterGameState>() : nullptr) {
                    snap.RoundNumber = GS->GetCurrentRoundNumber() + 1;
                    snap.RoundPhase = PhaseToString(GS->Phase);
                    snap.ShopOpen = (GS->Phase == EAresGamePhase::RoundStarting) || g_ManualShopOpen;
                    snap.PhaseTimeRemaining = GS->GetGamePhaseRemainingTime(false);
                }
            }
        }
    }

    AcquireSRWLockExclusive(&g_SnapLock);
    g_Snapshot = std::move(snap);
    ReleaseSRWLockExclusive(&g_SnapLock);
}

static void ExtractMinimapOnGameThread(UWorld* World, const std::string& mapCode, const std::string& mapPath) {
    if (!World || mapCode.empty()) return;
    LoadContentIndex();

    UAresGameInstance* GI = World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    UContentIndex* CI = GI ? GI->ContentIndexInstance : nullptr;

    UMapDataAsset* MapAsset = nullptr;
    if (CI) {
        for (auto& Pair : CI->ServiceIdToMap) {
            UMapDataAsset* Candidate = Pair.Value().DataAsset;
            if (!Candidate) continue;
            std::string url = Candidate->MapURL.ToString();
            if (url.find(mapCode) != std::string::npos || Candidate->GetName().find(mapCode) != std::string::npos) {
                MapAsset = Candidate;
                break;
            }
        }
    }
    if (!MapAsset) {
        for (UMapDataAsset* Candidate : GetObjectsOfClass<UMapDataAsset>()) {
            if (!Candidate || Candidate->GetName().find("Default__") == 0) continue;
            std::string url = Candidate->MapURL.ToString();
            if (url.find(mapCode) != std::string::npos || Candidate->GetName().find(mapCode) != std::string::npos) {
                MapAsset = Candidate;
                break;
            }
        }
    }

    UMapUIData* UIData = nullptr;
    if (MapAsset) {
        UClass* Cls = UKismetSystemLibrary::LoadClassAsset_Blocking(MapAsset->UIData);
        if (Cls && Cls->DefaultObject)
            UIData = Cls->DefaultObject->Cast<UMapUIData>();
    }
    if (!UIData) {
        for (UMapUIData* Candidate : GetObjectsOfClass<UMapUIData>()) {
            if (!Candidate) continue;
            std::string nm = Candidate->GetFullName();
            if (nm.find(mapCode) != std::string::npos) {
                UIData = Candidate;
                break;
            }
        }
    }

    if (!UIData) {
        NihonGS::Logger::Warn("Minimap: UMapUIData not found for %s", mapCode.c_str());
        return;
    }

    NihonGS::MinimapData result;
    result.MapCode = mapCode;

    // Query exact world -> minimap UV transform via UE4 SDK UMapUIData::ConvertWorldToScaleCoordinates
    const FVector2D p00 = UIData->ConvertWorldToScaleCoordinates(FVector2D(0.f, 0.f));
    const FVector2D pX  = UIData->ConvertWorldToScaleCoordinates(FVector2D(10000.f, 0.f));
    const FVector2D pY  = UIData->ConvertWorldToScaleCoordinates(FVector2D(0.f, 10000.f));
    const float dUx = (pX.X - p00.X) / 10000.f;
    const float dVx = (pX.Y - p00.Y) / 10000.f;
    const float dUy = (pY.X - p00.X) / 10000.f;
    const float dVy = (pY.Y - p00.Y) / 10000.f;
    if (fabsf(dUx * dVy - dUy * dVx) > 1e-12f) {
        result.HasTransform = true;
        result.U0 = p00.X; result.dUx = dUx; result.dUy = dUy;
        result.V0 = p00.Y; result.dVx = dVx; result.dVy = dVy;
    }

    // Check cached PNG in %TEMP% first
    wchar_t tempDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempDir);
    std::wstring fileNameW = L"NihonMinimap_" + Utf8ToWide(mapCode) + L".png";
    std::wstring fullPathW = std::wstring(tempDir) + fileNameW;

    auto WideToUtf8 = [](const std::wstring& ws) -> std::string {
        if (ws.empty()) return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return {};
        std::string s((size_t)n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), s.data(), n, nullptr, nullptr);
        return s;
    };

    if (GetFileAttributesW(fullPathW.c_str()) != INVALID_FILE_ATTRIBUTES) {
        result.PngPath = WideToUtf8(fullPathW);
    } else if (UTexture* Tex = UIData->DisplayIcon) {
        // Render real in-game minimap texture onto a UE4 RenderTarget2D
        UTextureRenderTarget2D* RT = UKismetRenderingLibrary::CreateRenderTarget2D(
            World, 512, 512, ETextureRenderTargetFormat::RTF_RGBA8, FLinearColor{ 0.f, 0.f, 0.f, 0.f });
        if (RT) {
            UCanvas* Canvas = nullptr;
            FVector2D Size{};
            FDrawToRenderTargetContext Ctx{};
            UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(World, RT, &Canvas, &Size, &Ctx);
            if (Canvas) {
                Canvas->K2_DrawTexture(Tex, FVector2D(0.f, 0.f), Size, FVector2D(0.f, 0.f), FVector2D(1.f, 1.f),
                    FLinearColor{ 1.f, 1.f, 1.f, 1.f }, EBlendMode::BLEND_Translucent, 0.f, FVector2D(0.5f, 0.5f));
            }
            UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(World, Ctx);

            UKismetRenderingLibrary::ExportRenderTarget(World, RT, FString(tempDir), FString(fileNameW.c_str()));
            if (GetFileAttributesW(fullPathW.c_str()) != INVALID_FILE_ATTRIBUTES) {
                result.PngPath = WideToUtf8(fullPathW);
            }
        }
    }

    AcquireSRWLockExclusive(&g_MinimapLock);
    result.Version = g_Minimap.Version + 1;
    g_Minimap = std::move(result);
    ReleaseSRWLockExclusive(&g_MinimapLock);
    NihonGS::Logger::Info("Minimap extracted for %s (transform=%d, png=%s, raw=%dx%d)",
        mapCode.c_str(), (int)g_Minimap.HasTransform, g_Minimap.PngPath.empty() ? "no" : "yes", g_Minimap.Width, g_Minimap.Height);
}

static void DrainGuiQueueOnGameThread() {
    PendingActionKind action = PendingActionKind::None;
    std::wstring mapUrl;
    std::vector<std::wstring> cmds;
    std::string reqMinimapCode, reqMinimapPath;

    AcquireSRWLockExclusive(&g_ActionLock);
    g_HasPendingAction.store(false);
    action = g_PendingAction;
    mapUrl = std::move(g_PendingMapUrl);
    g_PendingAction = PendingActionKind::None;
    while (!g_PendingCommands.empty()) {
        cmds.push_back(std::move(g_PendingCommands.front()));
        g_PendingCommands.pop();
    }
    if (!g_PendingMinimapCode.empty()) {
        reqMinimapCode = std::move(g_PendingMinimapCode);
        reqMinimapPath = std::move(g_PendingMinimapPath);
    }
    ReleaseSRWLockExclusive(&g_ActionLock);

    UWorld* World = UWorld::GetWorld();
    if (World) {
        if (!reqMinimapCode.empty()) {
            ExtractMinimapOnGameThread(World, reqMinimapCode, reqMinimapPath);
        }
        AShooterGameMode* GM = World->AuthorityGameMode ? World->AuthorityGameMode->Cast<AShooterGameMode>() : nullptr;
        AShooterGameState* GS = (GM && GM->GameState) ? GM->GameState->Cast<AShooterGameState>() : nullptr;

        if (action == PendingActionKind::OpenMap && !mapUrl.empty()) {
            g_MatchRequested.store(true);
            g_LastOpenedUrl = mapUrl;
            AresLog("[Nihon] Opening level: %ls (port %d)", mapUrl.c_str(), g_Settings.Port);
            UGameplayStatics::OpenLevel(World, FName(mapUrl.c_str()), false, L"");
        } else if (action == PendingActionKind::RestartMap && !g_LastOpenedUrl.empty()) {
            g_MatchRequested.store(true);
            AresLog("[Nihon] Restarting level: %ls", g_LastOpenedUrl.c_str());
            UGameplayStatics::OpenLevel(World, FName(g_LastOpenedUrl.c_str()), false, L"");
        } else if (action == PendingActionKind::ReturnToMenu) {
            g_MatchRequested.store(false);
            g_WorldListening.store(false);
            AresLog("[Nihon] Returning to MainMenuV2");
            UGameplayStatics::OpenLevel(World, FName(L"/Game/Maps/Menu/MainMenuV2"), false, L"");
        } else if (action == PendingActionKind::SetBuyPhase && GM && GS) {
            GS->MulticastSetPhase(EAresGamePhase::RoundStarting);
            GS->Phase = EAresGamePhase::RoundStarting;
            GS->SetShoppingEnabled(true);
            GM->OnPhaseChange.Process(EAresGamePhase::RoundStarting);
            GM->OnBuyPhaseUpdated.Process(true);
            GM->SetPhaseTimeRemaining((float)g_Settings.BuyPhaseSeconds);
            g_ManualShopOpen = true;
            AresLog("[Nihon] Forced Buy Phase (%ds)", g_Settings.BuyPhaseSeconds);
        } else if (action == PendingActionKind::SetInRound && GM && GS) {
            GS->MulticastSetPhase(EAresGamePhase::InRound);
            GS->Phase = EAresGamePhase::InRound;
            GS->SetShoppingEnabled(false);
            GM->OnPhaseChange.Process(EAresGamePhase::InRound);
            GM->OnBuyPhaseUpdated.Process(false);
            GM->SetPhaseTimeRemaining((float)g_Settings.RoundSeconds);
            g_ManualShopOpen = false;
            AresLog("[Nihon] Forced In Round (%ds)", g_Settings.RoundSeconds);
        } else if (action == PendingActionKind::NextRound && GM) {
            GM->CheatEndGamePhase();
            AresLog("[Nihon] Advancing game phase / next round");
        } else if (action == PendingActionKind::ToggleShop && GM && GS) {
            g_ManualShopOpen = !g_ManualShopOpen;
            GS->SetShoppingEnabled(g_ManualShopOpen);
            GM->AuthSetIgnoreShoppingRestrictionsEnabled(g_ManualShopOpen);
            GM->OnBuyPhaseUpdated.Process(g_ManualShopOpen);
            AresLog("[Nihon] Shop toggled: %s", g_ManualShopOpen ? "OPEN" : "CLOSED");
        } else if (action == PendingActionKind::GiveMaxResources) {
            Nihon_GiveMaxResourcesNow();
            AresLog("[Nihon] Granted max credits and abilities to all players");
        }

        for (const auto& cmd : cmds) {
            APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0);
            FString ret = UKismetSystemLibrary::ExecuteConsoleCommandWithRetVal(World, FString(cmd.c_str()), PC);
            std::string retStr = ret.ToString();
            if (!retStr.empty()) {
                NihonGS::Logger::Info("> %ls -> %s", cmd.c_str(), retStr.c_str());
            } else {
                NihonGS::Logger::Info("> %ls", cmd.c_str());
            }
        }
    }

    RefreshSnapshotOnGameThread();
}

static void* (*ProcessEventOG)(UObject*, UFunction*, void*) = nullptr;
static std::atomic<bool> g_InDrain{ false };
static ULONGLONG g_LastDrainTick = 0;

static void* HookedProcessEvent(UObject* Obj, UFunction* Function, void* Params) {
    if (!Function) return ProcessEventOG(Obj, Function, Params);

    const ULONGLONG now = GetTickCount64();
    if ((g_HasPendingAction.load(std::memory_order_relaxed) || now - g_LastDrainTick >= 100) && !g_InDrain.exchange(true)) {
        g_LastDrainTick = now;
        DrainGuiQueueOnGameThread();
        g_InDrain.store(false);
    }

    // Lock-free thread-local cache for UFunction* -> EEvent (eliminates shared_mutex contention on every ProcessEvent)
    thread_local std::unordered_map<UFunction*, EEvent> tl_EventCache;
    EEvent kind = EEvent::Other;
    auto it = tl_EventCache.find(Function);
    if (it != tl_EventCache.end()) {
        kind = it->second;
    } else {
        kind = GetEventInfo(Function).Kind;
        tl_EventCache.emplace(Function, kind);
    }

    switch (kind) {
    case EEvent::Skip:
        return nullptr;
    case EEvent::Stream:
        ReceiveNetworkStream(Obj, Params);
        break;
    case EEvent::Purchase:
    case EEvent::Sell:
        if (kind == EEvent::Sell || !OnAgentChosen(Obj, Params))
            ReceivePurchase(Obj, Params, kind == EEvent::Sell);
        return nullptr;
    case EEvent::Patch: {
        void* Result = ProcessEventOG(Obj, Function, Params);
        OnPatchBegin(Obj, false);
        return Result;
    }
    case EEvent::MapClick: {
        BeforeMapClick(Obj);
        void* Result = ProcessEventOG(Obj, Function, Params);
        OnMapClick(Obj, Params);
        return Result;
    }
    case EEvent::KnifeImpact:
        if (IsFriendlyKnife(Params)) return nullptr;
        break;
    default:
        break;
    }

    return ProcessEventOG(Obj, Function, Params);
}

static void InternalServerTryActivateAbility(UAbilitySystemComponent*, FGameplayAbilitySpecHandle Handle, bool, FPredictionKey*, void*) {
    AresLog("[Runtime] InternalServerTryActivateAbility Handle: %d", Handle.Handle);
}

} // namespace

namespace NihonGS {

bool GameServer::IsClientRole() {
    return false;
}

bool GameServer::Init(HMODULE) {
    PopulateCatalog();
    g_Running.store(true);

    for (int i = 0; i < 600 && g_Running.load(); ++i) {
        if (UEngine::GetEngine() && UWorld::GetWorld()) {
            break;
        }
        Sleep(100);
    }

    if (!UEngine::GetEngine() || !UWorld::GetWorld()) {
        Logger::Error("Timed out waiting for UEngine/UWorld");
        return false;
    }

    if (!g_ServerHooksInstalled.exchange(true)) {
        for (auto& Initter : Initters) {
            Initter();
        }

        if (g_Settings.DedicatedServer) {
            *(bool*)(ImageBase + 0x6C67BE9) = false; // GIsClient
            *(bool*)(ImageBase + 0x6C67BEA) = true;  // GIsServer
        }

        Hooking::Hook(ImageBase + Offsets::ProcessEvent, HookedProcessEvent, ProcessEventOG);
        Hooking::HookEvery<UAbilitySystemComponent>(0x7F8 / 8, &InternalServerTryActivateAbility);
    }

    g_SdkReady.store(true);
    Logger::Info("Valorant Gameserver (Full Ares MatchFlow + Agent Select + Shop) ready (GObjects=%d)", GetObjectCount());

    if (g_Settings.AutoStartMap) {
        StartMatch();
    }
    return true;
}

void GameServer::Shutdown() {
    g_Running.store(false);
}
ServerSettings& GameServer::Settings() { return g_Settings; }
GameCatalog& GameServer::Catalog() { PopulateCatalog(); return g_Catalog; }
ServerState GameServer::State() {
    if (!g_SdkReady.load()) return ServerState::Initializing;
    if (g_WorldListening.load()) return ServerState::Listening;
    return ServerState::Ready;
}
bool GameServer::IsSdkReady() { return g_SdkReady.load(); }

void GameServer::StartMatch() {
    if (!g_SdkReady.load()) return;
    Nihon_SyncBotNamesToBackend();
    std::wstring url = BuildTargetMapUrl();
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingMapUrl = std::move(url);
    g_PendingAction = PendingActionKind::OpenMap;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::RestartMatch() {
    if (!g_SdkReady.load()) return;
    Nihon_SyncBotNamesToBackend();
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::RestartMap;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::ReturnToMenu() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::ReturnToMenu;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::TriggerBuyPhase() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::SetBuyPhase;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::TriggerInRound() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::SetInRound;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::TriggerNextRound() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::NextRound;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::ToggleShop() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::ToggleShop;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::GiveMaxCreditsAndAbilities() {
    if (!g_SdkReady.load()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingAction = PendingActionKind::GiveMaxResources;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::QueueCommandUtf8(const std::string& cmd) {
    if (cmd.empty()) return;
    std::wstring wcmd = Utf8ToWide(cmd);
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingCommands.push(std::move(wcmd));
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

void GameServer::RequestMinimap(const std::string& mapCode, const std::string& mapPath) {
    if (!g_SdkReady.load() || mapCode.empty()) return;
    AcquireSRWLockExclusive(&g_ActionLock);
    g_PendingMinimapCode = mapCode;
    g_PendingMinimapPath = mapPath;
    g_HasPendingAction.store(true);
    ReleaseSRWLockExclusive(&g_ActionLock);
}

bool GameServer::GetMinimapData(MinimapData& outData) {
    AcquireSRWLockShared(&g_MinimapLock);
    const bool ready = !g_Minimap.MapCode.empty() && (!g_Minimap.PngPath.empty() || !g_Minimap.PixelsRGBA.empty());
    if (ready) outData = g_Minimap;
    ReleaseSRWLockShared(&g_MinimapLock);
    return ready;
}

void GameServer::SyncBotNamesToBackend() {
    Nihon_SyncBotNamesToBackend();
}

MatchSnapshot GameServer::GetSnapshot() {
    AcquireSRWLockShared(&g_SnapLock);
    MatchSnapshot copy = g_Snapshot;
    ReleaseSRWLockShared(&g_SnapLock);
    AcquireSRWLockShared(&g_BotLiveLock);
    for (int i = 0; i < 5; ++i) copy.LiveBots[i] = g_BotLive[i];
    ReleaseSRWLockShared(&g_BotLiveLock);
    return copy;
}

int GameServer::GetObjectCount() { return UObject::GObjects ? UObject::GObjects->Num() : 0; }

int GameServer::DumpObjects(const std::string& filePath) {
    if (!UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out.is_open()) return 0;
    int count = 0;
    for (int32 i = 0; i < UObject::GObjects->Num(); ++i) {
        UObject* obj = UObject::GObjects->GetByIndex(i);
        if (!obj) continue;
        out << "[" << i << "] " << obj->GetFullName() << "\n";
        ++count;
    }
    return count;
}

int GameServer::DumpClasses(const std::string& filePath) {
    if (!UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out.is_open()) return 0;
    int count = 0;
    for (int32 i = 0; i < UObject::GObjects->Num(); ++i) {
        UObject* obj = UObject::GObjects->GetByIndex(i);
        if (!obj || !obj->IsA(UClass::StaticClass())) continue;
        out << "[" << i << "] " << obj->GetFullName() << "\n";
        ++count;
    }
    return count;
}

int GameServer::DumpFunctions(const std::string& filePath) {
    if (!UObject::GObjects) return 0;
    std::ofstream out(filePath, std::ios::trunc);
    if (!out.is_open()) return 0;
    int count = 0;
    for (int32 i = 0; i < UObject::GObjects->Num(); ++i) {
        UObject* obj = UObject::GObjects->GetByIndex(i);
        if (!obj || !obj->IsA(UFunction::StaticClass())) continue;
        out << "[" << i << "] " << obj->GetFullName() << "\n";
        ++count;
    }
    return count;
}

} // namespace NihonGS

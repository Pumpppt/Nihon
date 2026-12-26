// Inclus par MatchFlow.cpp : choix de l'agent, cote client.
//
// Le vrai ecran 3D du jeu (PregameV2) est une carte a part. La DLL l'ouvre en local avant de
// rejoindre le serveur et remplit elle-meme son modele de donnees (UPregameViewModel), que le
// service en ligne remplit d'habitude. Une fois l'agent verrouille : ClientTravel vers le
// serveur, puis envoi du choix (SendAgent, recu dans ShooterGameMode.cpp).
// Secours si l'ecran ne s'ouvre pas : une liste au clavier, dessinee sur le HUD de la partie.

void LoadContentIndex(); // AresInventory.cpp
#include "LobbyLink.h"

struct FAgentName { const char* Code; const wchar_t* Name; };
static const FAgentName AgentNames[] = {
    { "Breach", L"BREACH" }, { "Clay", L"RAZE" }, { "Gumshoe", L"CYPHER" }, { "Hunter", L"SOVA" },
    { "Killjoy", L"KILLJOY" }, { "Pandemic", L"VIPER" }, { "Phoenix", L"PHOENIX" }, { "Sarge", L"BRIMSTONE" },
    { "Thorne", L"SAGE" }, { "Vampire", L"REYNA" }, { "Wraith", L"OMEN" }, { "Wushu", L"JETT" },
};

const char* AgentCode(int Index) // ShooterGameMode.cpp
{
    return Index >= 0 && Index < (int)std::size(AgentNames) ? AgentNames[Index].Code : nullptr;
}

// ServerSetDesiredClass n'est pas un appel reseau dans cette version. On passe donc par une
// demande d'achat sans objet, avec le numero de l'agent comme emplacement : elle arrive bien
// au serveur, qui la lit comme un choix tant que le joueur n'a pas de personnage.
static void SendAgent(AShooterPlayerController* PC, const std::string& Code)
{
    for (int i = 0; AgentCode(i); i++)
        if (Code == AgentCode(i))
            PC->ServerPurchase(nullptr, (EAresItemSlot)i, EAresPurchasableType::Upgrade);
}

// Serveur : agents deja en jeu, pour les joueurs encore sur l'ecran de choix.
static void TickLobbyHost()
{
    static std::vector<int> InGame;
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return HostLobby(InGame);
    Next = GetTickCount64() + 500;
    InGame.clear();
    for (AShooterPlayerController* PC : ConnectedPlayers())
        if (PC->CachedShooterCharacter)
            for (int i = 0; AgentCode(i); i++)
                if (PC->CachedShooterCharacter->Class->GetName().find(std::string(AgentCode(i)) + "_PC") == 0)
                    InGame.push_back(i);
    HostLobby(InGame);
}

// Fiches jouables de l'index du jeu (sans les variantes de tutoriel ou de prototype).
static std::vector<UCharacterDataAsset*> GetAgents()
{
    std::vector<UCharacterDataAsset*> Agents;
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World && World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    if (!Game || !Game->ContentIndexInstance)
        return Agents;
    for (auto& Pair : Game->ContentIndexInstance->ServiceIdToCharacter)
    {
        UCharacterDataAsset* Asset = Pair.Value().DataAsset;
        const std::string Code = Asset && Asset->GetName().find("NPE") == std::string::npos ? Asset->DeveloperName.ToString() : "";
        for (const FAgentName& Known : AgentNames)
            if (Code == Known.Code)
                Agents.push_back(Asset);
    }
    return Agents;
}

static const wchar_t* AgentName(UCharacterDataAsset* Asset)
{
    const std::string Code = Asset ? Asset->DeveloperName.ToString() : "";
    for (const FAgentName& Known : AgentNames)
        if (Code == Known.Code)
            return Known.Name;
    return L"?";
}

// Appel d'une fonction de l'interface (UMG n'est pas compile dans la DLL).
static bool CallUi(UObject* Object, const char* Name, void* Parms)
{
    UFunction* Function = Object ? Object->Class->FindFunction(Name) : nullptr;
    if (!Function)
    {
        AresLog("[Agent] fonction %s introuvable sur %s", Name, NameOf(Object).c_str());
        return false;
    }
    Object->ProcessEvent(Function, Parms);
    return true;
}

static UObject* WidgetLibrary()
{
    UClass* Class = FindObject<UClass>(L"/Script/UMG.WidgetBlueprintLibrary");
    return Class ? Class->DefaultObject : nullptr;
}

static std::string PickedCode; // nom interne de l'agent choisi
static bool bPicked = false, bTextMenu = false, bSelectBroken = false;
static int MenuIndex = 0;

// Touche enfoncee depuis le dernier appel, seulement si le jeu est au premier plan.
static bool TappedKey(int Key)
{
    static std::unordered_map<int, bool> Was;
    DWORD Process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &Process);
    const SHORT State = GetAsyncKeyState(Key);
    const bool bFront = Process == GetCurrentProcessId(), bDown = bFront && (State & 0x8000);
    const bool bTapped = bFront && ((bDown && !Was[Key]) || (!bDown && !Was[Key] && (State & 1)));
    Was[Key] = bDown;
    return bTapped;
}

// ---------------------------------------------------------------------------
// Ecran 3D
// ---------------------------------------------------------------------------
static const float kSelectTime = 90.f;
static std::atomic<int> LobbyStage{ 0 }; // 0 attente, 1 ouvert, 2 verrouille, 3 depart, -1 echec
static APlayerController* LobbyPC = nullptr;
static UPregameViewController* LobbyController = nullptr;
static UObject* LobbyHud = nullptr;
static UCharacterDataAsset* LobbyAgent = nullptr;
static uint64 LobbyOpenedAt = 0, LobbyLockedAt = 0;

// Previent les ecrans abonnes, comme le fait le code du jeu apres chaque changement.
template <typename T>
static void Announce(void* Delegate, T Value)
{
    alignas(16) uint8 Parms[0x20] = {};
    memcpy(Parms, &Value, sizeof(Value));
    ((void (*)(void*, void*))(ImageBase + 0x12B9550))(Delegate, Parms);
}

// Les autres joueurs du meme serveur, sur leur propre ecran.
static std::vector<FLobbyMate> LobbyMates;
struct FMateCard { uint32 ID; UPregamePlayerModel* Model; };
static std::vector<FMateCard> MateCards;

static bool IsTaken(UCharacterDataAsset* Agent) // verrouille par un autre
{
    const std::string Code = Agent->DeveloperName.ToString();
    for (const FLobbyMate& Mate : LobbyMates)
        if (Mate.bLocked && AgentCode(Mate.Agent) && Code == AgentCode(Mate.Agent))
            return true;
    return false;
}

static void SyncMates()
{
    UPregameViewModel* Model = LobbyController->ViewModel;
    TArray<UPregamePlayerModel*>& Players = Model->AlliedTeam->Players;
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    const bool bMeLocked = LobbyStage == 2;
    int Mine = -1;
    for (int i = 0; LobbyAgent && AgentCode(i); i++)
        if (LobbyAgent->DeveloperName.ToString() == AgentCode(i))
            Mine = i;
    SyncLobby(Mine, bMeLocked, MyRank().Tier, LobbyMates);

    for (size_t n = 0; n < MateCards.size();) // partis
    {
        const FMateCard Card = MateCards[n];
        bool bHere = false;
        for (const FLobbyMate& Mate : LobbyMates)
            bHere |= Mate.ID == Card.ID;
        if (bHere)
        {
            ++n;
            continue;
        }
        MateCards.erase(MateCards.begin() + n);
        int Kept = 0;
        for (int i = 0; i < Players.Num(); i++)
            if (Players[i] != Card.Model)
                Players[Kept++] = Players[i];
        *(int32*)(__int64(&Players) + 8) = Kept;
        Announce(&Model->AlliedTeam->OnPlayerRemoved, Card.Model);
        AresLog("[Lobby] un allie est parti");
    }

    for (const FLobbyMate& Mate : LobbyMates)
    {
        UPregamePlayerModel* Card = nullptr;
        for (const FMateCard& Known : MateCards)
            if (Known.ID == Mate.ID)
                Card = Known.Model;
        if (!Card)
        {
            UObject* Made = UGameplayStatics::SpawnObject(UPregamePlayerModel::StaticClass(), Model);
            Card = Made ? Made->Cast<UPregamePlayerModel>() : nullptr;
            if (!Card)
                continue;
            Card->SetCompetitiveTier(Mate.Tier);
            MateCards.push_back({ Mate.ID, Card });
            Players.Add(Card);
            Announce(&Model->AlliedTeam->OnPlayerAdded, Card);
            AresLog("[Lobby] un allie est sur l'ecran (%d joueurs)", Players.Num());
        }
        UCharacterDataAsset* Agent = nullptr;
        for (UCharacterDataAsset* Known : Agents)
            if (AgentCode(Mate.Agent) && Known->DeveloperName.ToString() == AgentCode(Mate.Agent))
                Agent = Known;
        if (Agent && Card->Character != Agent)
        {
            Card->Character = Agent;
            Announce(&Card->OnCharacterChanged, Agent);
            AresLog("[Lobby] un allie regarde %s", AgentCode(Mate.Agent));
        }
        if (Card->bIsLockedIn != Mate.bLocked)
        {
            Card->bIsLockedIn = Mate.bLocked;
            Announce(&Card->OnLockedInChanged, Mate.bLocked);
            AresLog("[Lobby] un allie a verrouille: %d", (int)Mate.bLocked);
        }
    }

    for (UCharacterDataAsset* Agent : Agents)
    {
        const bool bMine = Agent == LobbyAgent;
        bool bSeen = false;
        for (const FMateCard& Card : MateCards)
            bSeen |= Card.Model->Character == Agent;
        EPregameCharacterState State = bSeen ? EPregameCharacterState::SelectedByOther : EPregameCharacterState::Free;
        if (bMine)
            State = bMeLocked ? EPregameCharacterState::LockedByMe : EPregameCharacterState::SelectedByMe;
        if (IsTaken(Agent) && !(bMine && bMeLocked))
            State = EPregameCharacterState::LockedByOther;
        if (Model->GetCharacterState(Agent) != State)
            Model->SetCharacterState(Agent, State);
    }
    if (LobbyAgent && !bMeLocked)
    {
        const EPregameLockInState Lock = IsTaken(LobbyAgent) ? EPregameLockInState::CannotLockIn : EPregameLockInState::CanLockIn;
        if (Model->LockInState != Lock)
        {
            Model->LockInState = Lock;
            Announce(&Model->OnPregameLockInStateChanged, Lock);
        }
    }
}

static bool MatesStillChoosing()
{
    for (const FLobbyMate& Mate : LobbyMates)
        if (!Mate.bLocked)
            return true;
    return false;
}

static void LobbySelect(UCharacterDataAsset* Agent)
{
    UPregameViewModel* Model = LobbyController->ViewModel;
    UPregamePlayerModel* Player = Model->LocalPlayer;
    if (LobbyStage != 1 || !Agent || !Player || Agent == LobbyAgent || IsTaken(Agent))
        return;
    if (LobbyAgent)
        Model->SetCharacterState(LobbyAgent, EPregameCharacterState::Free);
    LobbyAgent = Agent;
    Model->SetCharacterState(Agent, EPregameCharacterState::SelectedByMe);
    Player->Character = Agent;
    Announce(&Player->OnCharacterChanged, Agent);
    Model->LocalCharacter = Agent;
    Announce(&Model->OnLocalCharacterChanged, Agent);
    Model->LockInState = EPregameLockInState::CanLockIn;
    Announce(&Model->OnPregameLockInStateChanged, Model->LockInState);
    AresLog("[Lobby] agent selectionne: %s (etat %d)", Agent->DeveloperName.ToString().c_str(), (int)Model->GetCharacterState(Agent));
}

static void LobbyLock(UCharacterDataAsset* Agent)
{
    if (LobbyStage != 1 || !Agent)
        return;
    LobbySelect(Agent);
    if (IsTaken(Agent)) // un allie l'a pris juste avant
        return;
    UPregameViewModel* Model = LobbyController->ViewModel;
    UPregamePlayerModel* Player = Model->LocalPlayer;
    LobbyStage = 2;
    LobbyLockedAt = GetTickCount64();
    PickedCode = Agent->DeveloperName.ToString();
    bPicked = true;
    AresLog("[Lobby] agent verrouille: %s", PickedCode.c_str());
    Model->SetCharacterState(Agent, EPregameCharacterState::LockedByMe);
    Player->bIsLockedIn = true;
    Announce(&Player->OnLockedInChanged, true);
    Model->LockInState = EPregameLockInState::LockedIn;
    Announce(&Model->OnPregameLockInStateChanged, Model->LockInState);
    Model->bIsLocalPlayerLockedIn = true;
    Announce(&Model->OnIsLocalPlayerLockedInChanged, true);
}

// Clics de l'ecran. Les fonctions d'origine envoient une demande au service en ligne.
static UCharacterDataAsset* ClickedAgent = nullptr;
static void (*SelectCharacterOG)(UPregameViewController*, UCharacterDataAsset*);
static void SelectCharacter(UPregameViewController* Controller, UCharacterDataAsset* Agent)
{
    ClickedAgent = Agent;
    if (Controller == LobbyController && !RunGuarded([] { LobbySelect(ClickedAgent); }))
        AresLog("[Lobby] ERREUR pendant la selection");
}

static void (*LockCharacterOG)(UPregameViewController*, UCharacterDataAsset*);
static void LockCharacter(UPregameViewController* Controller, UCharacterDataAsset* Agent)
{
    ClickedAgent = Agent;
    if (Controller == LobbyController && !RunGuarded([] { LobbyLock(ClickedAgent); }))
        AresLog("[Lobby] ERREUR pendant le verrouillage");
}

static void FillLobbyUnsafe()
{
    AHUD* Hud = LobbyHud->Cast<AHUD>();
    LobbyPC = Hud ? Hud->PlayerOwner : nullptr;
    APregamePlayerController* PC = LobbyPC ? LobbyPC->Cast<APregamePlayerController>() : nullptr;
    LobbyController = PC ? PC->PregameViewController : nullptr;
    UPregameViewModel* Model = LobbyController ? LobbyController->ViewModel : nullptr;
    AresLog("[Lobby] joueur=%s controleur=%s modele=%s", NameOf(LobbyPC).c_str(), NameOf(LobbyController).c_str(), NameOf(Model).c_str());
    if (!Model || !Model->AlliedTeam)
        return;

    LoadContentIndex();
    UAresGameInstance* Game = UWorld::GetWorld()->OwningGameInstance->Cast<UAresGameInstance>();
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    if (Agents.empty())
        return;

    // Tous les agents sont disponibles sur ce serveur prive.
    UInventoryManager* Inventory = Game->ClientGameInstance->InventoryManager;
    if (!Inventory->CharacterModels.Num())
        Inventory->BuildCharacterCatalog();
    int Unlocked = 0;
    for (UCharacterInventoryModel* Item : Inventory->CharacterModels)
        if (Item && std::find(Agents.begin(), Agents.end(), Item->CharacterDataAsset) != Agents.end())
        {
            Item->bIsEnabled = Item->bIsOwned = true;
            Unlocked += Item->GetIsUnlocked();
        }

    UContentIndex* Index = Game->ContentIndexInstance;
    for (auto& Pair : Index->ServiceIdToMap)
        if (Pair.Value().DataAsset && Pair.Value().DataAsset->GetName().find("Ascent") != std::string::npos)
            Model->Map = Pair.Value().DataAsset;
    for (auto& Pair : Index->ServiceIdToGameMode)
        if (Pair.Value().DataAsset && Pair.Value().DataAsset->GetName().find("Bomb") != std::string::npos)
            if (!Model->GameMode || Pair.Value().DataAsset->GetName().size() < Model->GameMode->GetName().size())
                Model->GameMode = Pair.Value().DataAsset;
    Model->SetQueueID(FString(L"competitive"));

    UObject* Made = UGameplayStatics::SpawnObject(UPregamePlayerModel::StaticClass(), Model);
    UPregamePlayerModel* Player = Made ? Made->Cast<UPregamePlayerModel>() : nullptr;
    if (!Player)
        return;
    Player->bIsLocalPlayer = true;
    Player->SetCompetitiveTier(MyRank().Tier);
    if (Game && Game->ClientGameInstance && Game->ClientGameInstance->PlatformPlayerManager) {
        if (UPlatformPlayer* LocalPP = Game->ClientGameInstance->PlatformPlayerManager->GetLocalPlatformPlayer()) {
            Player->PlatformPlayer = LocalPP;
            Player->Subject = LocalPP->GetSubject();
            Player->DisplayName = LocalPP->GetTrueDisplayName().GameName;
        }
    }
    Model->AlliedTeam->Players.Add(Player);
    Announce(&Model->AlliedTeam->OnPlayerAdded, Player);
    Model->LocalPlayer = Player;
    Announce(&Model->OnLocalPlayerChanged, Player);
    Model->State = EPregameMatchState::CharacterSelectActive;
    Announce(&Model->OnStateChanged, Model->State);
    ((void (*)(UPregameViewModel*, float))(ImageBase + 0x1D249E0))(Model, kSelectTime); // fin du compte a rebours
    Model->TimeRemainingInPhase = kSelectTime;

    for (APregameCharacterSelectSpawner* Spawner : GetObjectsOfClass<APregameCharacterSelectSpawner, true>())
        if (Spawner->GetName().find("Default__") != 0 && !Spawner->PregameViewController)
        {
            AresLog("[Lobby] decor %s relie", Spawner->GetName().c_str());
            Spawner->Initialize(LobbyController);
        }
    AresLog("[Lobby] pret: agents=%d disponibles=%d/%d carte=%s mode=%s", (int)Agents.size(), Unlocked, Inventory->CharacterModels.Num(), NameOf(Model->Map).c_str(), NameOf(Model->GameMode).c_str());
    LobbyOpenedAt = GetTickCount64();
    LobbyStage = 1;
    if (LobbyPC && LobbyPC->PlayerCameraManager)
        LobbyPC->PlayerCameraManager->StartCameraFade(1.f, 0.f, 0.55f, FLinearColor{ 0.f, 0.f, 0.f, 1.f }, true, false);
}

void OnLobbyHud(UObject* Hud) // Launch.cpp : juste avant que le HUD cree l'ecran
{
    if (LobbyStage != 0)
        return;
    LobbyHud = Hud;
    if (!RunGuarded(FillLobbyUnsafe) || LobbyStage != 1)
    {
        AresLog("[Lobby] ERREUR : ecran 3D indisponible");
        LobbyStage = -1;
    }
}

static void SetMenuInput(APlayerController* PC, UObject* Widget)
{
    if (Widget)
    {
        struct { APlayerController* PC; UObject* Focus; uint8 Lock; } Mode{ PC, Widget, 0 };
        CallUi(WidgetLibrary(), "SetInputMode_UIOnlyEx", &Mode);
    }
    else
    {
        struct { APlayerController* PC; } Mode{ PC };
        CallUi(WidgetLibrary(), "SetInputMode_GameOnly", &Mode);
    }
    PC->bShowMouseCursor = Widget != nullptr;
}

static void LobbyTickUnsafe()
{
    static int Lost = 0;
    const uint64 Now = GetTickCount64();
    static bool bMatesBroken = false;
    if (!bMatesBroken && !RunGuarded(SyncMates))
    {
        bMatesBroken = true;
        LobbyMates.clear();
        AresLog("[Lobby] ERREUR : affichage des allies coupe");
    }
    // Wait for agent lock-in animation/voiceline, play pregame-finished transition + smooth fade, then travel
    static uint64 FadeStartAt = 0;
    if (LobbyStage == 2 && Now - LobbyLockedAt > 3000 && (!MatesStillChoosing() || Now - LobbyLockedAt > 100000))
    {
        if (FadeStartAt == 0)
        {
            FadeStartAt = Now;
            if (LobbyController && LobbyController->ViewModel)
            {
                UPregameViewModel* Model = LobbyController->ViewModel;
                Model->State = EPregameMatchState::CharacterSelectFinished;
                Announce(&Model->OnStateChanged, Model->State);
                Model->bIsPregameFinished = true;
                Announce(&Model->OnIsPregameFinishedChanged, true);
            }
            if (LobbyPC && LobbyPC->PlayerCameraManager)
                LobbyPC->PlayerCameraManager->StartCameraFade(0.f, 1.f, 0.65f, FLinearColor{ 0.f, 0.f, 0.f, 1.f }, true, true);
        }
        else if (Now - FadeStartAt >= 700)
        {
            FadeStartAt = 0;
            LobbyStage = 3;
            const std::wstring Address = ServerAddress();
            AresLog("[Nihon][Match] Traveling to match server (%s, agent=%s)", std::string(Address.begin(), Address.end()).c_str(), PickedCode.c_str());
            LobbyPC->ClientTravel(FString(Address.c_str()), ETravelType::TRAVEL_Absolute, false, FGuid());
        }
    }
    if (LobbyStage != 1)
        return;

    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    if (Agents.empty())
        return;
    int At = -1;
    for (size_t i = 0; i < Agents.size(); i++)
        if (Agents[i] == LobbyAgent)
            At = (int)i;
    // Le clavier marche aussi, au cas ou la souris serait bloquee.
    const int Step = (TappedKey(VK_RIGHT) ? 1 : 0) - (TappedKey(VK_LEFT) ? 1 : 0);
    const int Total = (int)Agents.size();
    for (int n = 1; Step && n <= Total; n++) // saute les agents pris
    {
        UCharacterDataAsset* Next = Agents[(At < 0 ? n - 1 : At + Step * n + Total * 2) % Total];
        if (IsTaken(Next))
            continue;
        LobbySelect(Next);
        break;
    }
    if (TappedKey(VK_RETURN) && LobbyAgent)
        LobbyLock(LobbyAgent);

    // Deux clics sans aucun effet : la souris est captee par la partie, on la rend a l'ecran.
    if (!LobbyAgent && TappedKey(VK_LBUTTON) && ++Lost % 2 == 0)
    {
        UObject** Widget = ValueOf<UObject*>(LobbyHud, "Widget");
        AresLog("[Lobby] clics sans effet, ecran=%s, curseur=%d : souris rendue a l'ecran", Widget ? NameOf(*Widget).c_str() : "?", (int)LobbyPC->bShowMouseCursor);
        if (Widget && *Widget)
            SetMenuInput(LobbyPC, *Widget);
    }

    if (Now - LobbyOpenedAt > (uint64)(kSelectTime * 1000.f)) // temps ecoule
    {
        UCharacterDataAsset* Last = LobbyAgent && !IsTaken(LobbyAgent) ? LobbyAgent : nullptr;
        for (UCharacterDataAsset* Agent : Agents)
            if (!Last && Agent->DeveloperName.ToString() == "Wushu" && !IsTaken(Agent))
                Last = Agent;
        for (UCharacterDataAsset* Agent : Agents)
            if (!Last && !IsTaken(Agent))
                Last = Agent;
        LobbyLock(Last ? Last : Agents[0]);
    }
}

// Minuterie de l'ecran (quatre fois par seconde, fil du jeu).
static bool (*LobbyTickerOG)(void* Delegate, float DeltaTime);
static bool LobbyTicker(void* Delegate, float DeltaTime)
{
    const bool bContinue = LobbyTickerOG(Delegate, DeltaTime);
    static bool bBroken = false;
    if (!bBroken && LobbyStage > 0 && LobbyStage < 3 && !RunGuarded(LobbyTickUnsafe))
    {
        bBroken = true;
        AresLog("[Lobby] ERREUR : ecran 3D arrete");
        LobbyStage = -1;
    }
    return bContinue;
}

// Launch.cpp : installe l'ecran, false si le jeu n'est pas dans l'etat voulu.
bool PrepareLobby()
{
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World && World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    UAresClientGameInstance* Client = Game ? Game->ClientGameInstance : nullptr;
    if (!Client || !Client->PregameManager || !Client->ConfigManager || !Client->InventoryManager || !Client->PlatformPlayerManager || !Game->ContentIndexInstance)
    {
        AresLog("[Lobby] services du jeu absents (instance=%s): liste au clavier", NameOf(Client).c_str());
        return false;
    }
    Hooking::Hook(ImageBase + 0x1D23E60, SelectCharacter, SelectCharacterOG);
    Hooking::Hook(ImageBase + 0x1D1DBF0, LockCharacter, LockCharacterOG);
    Hooking::Hook(ImageBase + 0x1D18DA0, LobbyTicker, LobbyTickerOG);
    AresLog("[Lobby] crochets: %s", SelectCharacterOG && LockCharacterOG && LobbyTickerOG ? "ok" : "ECHEC");
    return SelectCharacterOG && LockCharacterOG && LobbyTickerOG;
}

int GetLobbyStage() { return LobbyStage; }

// ---------------------------------------------------------------------------
// Dans la partie : envoi du choix, ou liste de secours
// ---------------------------------------------------------------------------
static void ClientAgentSelectUnsafe()
{
    static uint64 ReadyAt = 0, SentAt = 0;
    static bool bDone = false, bOpened = false;
    static AActor* View = nullptr;
    const uint64 Now = GetTickCount64();
    UWorld* World = UWorld::GetWorld();
    APlayerController* Local = World && World->GameState ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    if (!PC || !World->GameState->Cast<AShooterGameState>())
        return;

    if (PC->Pawn && PC->Pawn->IsA(AShooterCharacter::StaticClass()))
    {
        if (bDone)
            return;
        bDone = true;
        bTextMenu = false;
        AresLog("[Agent] personnage recu: %s", PC->Pawn->GetName().c_str());
        SetMenuInput(PC, nullptr);
        if (View && PC->GetViewTarget() == View)
            PC->SetViewTargetWithBlend(PC->Pawn, 0.f, EViewTargetBlendFunction::VTBlend_Linear, 1.f, false);
        return;
    }
    if (bDone || !PC->PlayerState)
        return;
    if (!ReadyAt)
        ReadyAt = Now;

    if (!bOpened)
    {
        bOpened = true;
        for (AShooterTeamStart* Start : GetObjectsOfClass<AShooterTeamStart, true>())
            if (!View && Start->GetName().find("Default__") != 0)
                View = Start;
        if (View) // evite un ecran noir en attendant le personnage
            PC->SetViewTargetWithBlend(View, 0.f, EViewTargetBlendFunction::VTBlend_Linear, 1.f, false);
    }

    if (bPicked)
    {
        bTextMenu = false;
        if (Now - SentAt < 2000) // redemande tant que le personnage n'arrive pas
            return;
        SentAt = Now;
        static bool bLoaded = false;
        if (!bLoaded) // le personnage est charge avant d'etre recu du serveur
        {
            bLoaded = true;
            LoadContentIndex();
            for (UCharacterDataAsset* Agent : GetAgents())
                if (Agent->DeveloperName.ToString() == PickedCode)
                    AresLog("[Agent] charge: %s", NameOf(UKismetSystemLibrary::LoadClassAsset_Blocking(Agent->Character)).c_str());
        }
        AresLog("[Agent] choix envoye: %s", PickedCode.c_str());
        SendAgent(PC, PickedCode);
        return;
    }

    if (Now - ReadyAt < 1000)
        return;
    if (!bTextMenu)
    {
        LoadContentIndex();
        AresLog("[Agent] liste au clavier: %d agents", (int)GetAgents().size());
        bTextMenu = true;
    }
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    const int Count = (int)Agents.size();
    if (!Count)
        return;
    if (TappedKey(VK_LEFT) || TappedKey(VK_UP))
        MenuIndex += Count - 1;
    if (TappedKey(VK_RIGHT) || TappedKey(VK_DOWN))
        ++MenuIndex;
    MenuIndex %= Count;
    if (TappedKey(VK_RETURN))
    {
        PickedCode = Agents[MenuIndex]->DeveloperName.ToString();
        bPicked = true;
    }
}

static void ClientAgentSelect()
{
    if (bSelectBroken || RunGuarded(ClientAgentSelectUnsafe))
        return;
    bSelectBroken = true;
    bTextMenu = false;
    AresLog("[Agent] ERREUR : choix coupe, le serveur choisira tout seul");
}

static void DrawAgentMenu(AShooterHUD* Hud)
{
    if (!bTextMenu)
        return;
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    const float Unit = Hud->Canvas->SizeY / 1080.f;
    UFont* Font = Hud->EndOfRoundFont ? Hud->EndOfRoundFont : Hud->BigFont;
    FLinearColor Back{}, White{}, Red{};
    Back.A = 0.75f;
    White.R = White.G = White.B = White.A = Red.R = Red.A = 1.f;
    Red.G = Red.B = 0.27f;
    const float Wide = 620.f * Unit, Top = 150.f * Unit;
    Hud->DrawRect(Back, (Hud->Canvas->SizeX - Wide) * 0.5f, Top, Wide, (170.f + 46.f * Agents.size()) * Unit);
    DrawCentered(Hud, L"CHOISIS TON AGENT", Font, Top + 20.f * Unit, 48.f * Unit, White);
    for (size_t i = 0; i < Agents.size(); i++)
        DrawCentered(Hud, AgentName(Agents[i]), Font, Top + (90.f + 46.f * i) * Unit, 34.f * Unit, (int)i == MenuIndex ? Red : White);
    DrawCentered(Hud, L"Fl\u00E8ches pour choisir, Entr\u00E9e pour valider", Font, Top + (115.f + 46.f * Agents.size()) * Unit, 24.f * Unit, White);
}
#include <pch.h>
#include <Headers/Modules/ShooterGame/ShooterGameMode.h>
INIT_MODULE(ShooterGameMode);

void LoadContentIndex(); // AresInventory.cpp
void PrewarmMatchAssets(AShooterGameState* GameState); // MatchFlow.cpp
void AresLog(const char* Format, ...);

bool ShooterGameMode::ReadyToStartMatch(AShooterGameMode* _this)
{
    AShooterGameState* GameState = _this->GameState->Cast<AShooterGameState>();

    static bool bInit = false;
    if (!bInit)
    {
        LoadContentIndex();
        GameState->MatchInfo.MatchID = L"88a1b12a-52ac-42b6-b443-a59bee67977e";
        AAresWorldSettings* WorldSettings = UWorld::GetWorld()->K2_GetWorldSettings()->Cast<AAresWorldSettings>();
        for (auto Level : WorldSettings->GetSublevelsToStreamForGameMode(_this->Class, _this->GameModeSublevelKeys))
        {
            bool Success = false;
            FName LevelName = Level.ObjectID.AssetPathName;
            ULevelStreamingDynamic::LoadLevelInstance(UWorld::GetWorld(), UKismetStringLibrary::Conv_NameToString(LevelName), FVector(), FRotator(), &Success);
        }
        PrewarmMatchAssets(GameState);
        bInit = true;
        return false;
    }

    static bool bFirst = true;
    bool bReady = UWorld::GetWorld()->NetDriver ? UWorld::GetWorld()->NetDriver->ClientConnections.Num() > 0 : false;
    static int LastReady = -1;
    if (LastReady != (int)bReady)
    {
        LastReady = bReady;
        AresLog("[Nihon][Match] %s: %s", _this->Class->GetName().c_str(), bReady ? "client connected" : "waiting for clients");
    }
    if (bReady && bFirst)
    {
    /*    bFirst = false;

        UStateComponent* StateComponent = _this->StateMachine->GetCurrentState();
        if (StateComponent)
        {
            if (UTimeGameStateComponent* TimeState = StateComponent->Cast<UTimeGameStateComponent>())
            {
                printf("[Runtime] NextGameState: %s\n", TimeState->NextGameState->GetName().c_str());
                _this->OnRoundPlayersReady.Process();
                TimeState->SetNewTimeoutTime(0.05f);
                UStateComponent* Next = nullptr;

                for (auto& Pair : _this->StateMachine->States)
                {
                    UStateComponent* State = Pair.Key();
                    if (!State)
                        continue;

                    std::string Name = State->GetName();

                    if (Name.find("Setup") != std::string::npos)
                    {
                        Next = State;
                        break;
                    }
                }

                if (UTimeGameStateComponent* NextState = Next->Cast<UTimeGameStateComponent>())
                {
                    TimeState->GoToStateAndSkipTimedEvents(NextState, 0.05f);

                    UFunction* ResetAllPlayers = _this->Class->FindFunction("ResetAllPlayers");
                    if (ResetAllPlayers)
                        _this->ProcessEvent(ResetAllPlayers, nullptr);
                    _this->AuthResetRound(false);

                    const TArray<UBaseTeamComponent*>& Teams = GameState->GetAllTeamComponents();

                    for (UBaseTeamComponent* Team : Teams)
                    {
                        if (!Team)
                            continue;

                        _this->DisablePlayerStartsByTagAndAlliance(TEXT("None"), Team, EAresAlliance::Alliance_Neutral);
                        _this->EnablePlayerStartsByTagAndAlliance(TEXT("None"), Team, EAresAlliance::Alliance_Ally);
                    }
                }
            }
        }*/
    }
    return bReady;
}

void AresLog(const char* Format, ...); // Launch.cpp

// ---------------------------------------------------------------------------
// Armes donnees au spawn, en plus du kit de depart. Trois sources, dans l'ordre :
//   1. la fiche de l'arme (PrimaryAsset), qui contient le vrai chemin ;
//   2. le chemin direct du Blueprint ;
//   3. les armes de la boutique deja chargees, d'apres le nom de classe.
// Ares_Server.log indique la source retenue, ou la liste de la boutique si
// aucune ne marche.
// ---------------------------------------------------------------------------
struct FWeaponSource
{
    const char* Label;
    const wchar_t* PrimaryAsset;
    const wchar_t* Blueprint;
    const char* ShopName;
};
static const FWeaponSource kSidearm = { "Classic", L"/Game/Equippables/Guns/Sidearms/BasePistol/BasePistolPrimaryAsset.BasePistolPrimaryAsset_C",
                                        L"/Game/Equippables/Guns/Sidearms/BasePistol/BasePistol.BasePistol_C", "BasePistol" };
static const FWeaponSource kPrimary = { "Vandal", L"/Game/Equippables/Guns/Rifles/AK/AKPrimaryAsset.AKPrimaryAsset_C",
                                        L"/Game/Equippables/Guns/Rifles/AK/AssaultRifle_AK.AssaultRifle_AK_C", "AssaultRifle_AK" };

static bool IsEquippableClass(UClass* Class)
{
    return Class && Class->DefaultObject && Class->DefaultObject->IsA(AAresEquippable::StaticClass());
}

static UClass* FindWeaponClass(const FWeaponSource& Source)
{
    if (UClass* AssetClass = FindObject<UClass>(Source.PrimaryAsset))
    {
        if (AssetClass->DefaultObject && AssetClass->DefaultObject->IsA(UEquippableDataAsset::StaticClass()))
        {
            UClass* Class = UKismetSystemLibrary::LoadClassAsset_Blocking(((UEquippableDataAsset*)AssetClass->DefaultObject)->Equippable);
            if (IsEquippableClass(Class))
            {
                AresLog("[Server] %s trouve par sa fiche: %s", Source.Label, Class->GetFullName().c_str());
                return Class;
            }
        }
    }

    if (UClass* Class = FindObject<UClass>(Source.Blueprint))
    {
        if (IsEquippableClass(Class))
        {
            AresLog("[Server] %s trouve par son chemin: %s", Source.Label, Class->GetFullName().c_str());
            return Class;
        }
    }

    std::vector<UAresPurchasableEquippable*> Shop = GetObjectsOfClass<UAresPurchasableEquippable>();
    for (UAresPurchasableEquippable* Item : Shop)
    {
        UClass* Class = Item->EquippableClass;
        if (IsEquippableClass(Class) && Class->GetName().find(Source.ShopName) != std::string::npos)
        {
            AresLog("[Server] %s trouve par la boutique: %s", Source.Label, Class->GetFullName().c_str());
            return Class;
        }
    }

    AresLog("[Server] %s INTROUVABLE, %d articles en boutique:", Source.Label, (int)Shop.size());
    for (UAresPurchasableEquippable* Item : Shop)
    {
        UClass* Class = Item->EquippableClass;
        if (Class)
            AresLog("[Server]   %s", Class->GetFullName().c_str());
    }
    return nullptr;
}

// Debut de manche : chargeur et reserve repartent pleins, meme entames.
void RefillAmmo(AAresEquippable* Weapon)
{
    for (UActorComponent* Component : Weapon->GetComponentsByClass(UAmmoComponent::StaticClass()))
    {
        UAmmoComponent* Ammo = (UAmmoComponent*)Component;
        const int32 Before = Ammo->AuthResourceAmount, Max = Ammo->GetMaxAmmo();
        if (Max > Before)
            Ammo->Replenish(Max - Before);
        AresLog("[Munitions] nouvelle manche, %s %s: %d -> %d / %d", Weapon->GetName().c_str(), Ammo->GetName().c_str(), Before, Ammo->AuthResourceAmount, Max);
    }
    Weapon->ForceNetUpdate();
}

// Remplit chargeur et reserve s'ils sont vides, et note l'etat des munitions.
void FillAmmo(AAresEquippable* Weapon)
{
    for (UAmmoComponent* Ammo : GetObjectsOfClass<UAmmoComponent>())
    {
        if (Ammo->Outer != Weapon)
            continue;
        const int32 Before = Ammo->AuthResourceAmount;
        const int32 Max = Ammo->GetMaxAmmo();
        if (Before <= 0 && Ammo->PredictedResourceAmount > 0)
            Ammo->AuthResourceAmount = Ammo->PredictedResourceAmount;
        else if (Before <= 0 && Max > 0)
            Ammo->Replenish(Max);
        AresLog("[Server]   munitions %s: %d -> %d / %d", Ammo->GetName().c_str(), Before, Ammo->AuthResourceAmount, Max);
    }
}

static void GiveWeapon(AShooterCharacter* Character, const FWeaponSource& Source)
{
    UClass* Class = FindWeaponClass(Source);
    if (!Class)
        return;

    TSubclassOf<AAresEquippable> AsSubclass = Class;
    AAresEquippable* Weapon = Character->Inventory->AuthCreateAndAddEquippable(AsSubclass);
    AresLog("[Server] %s: %s", Source.Label, Weapon ? Weapon->GetName().c_str() : "creation ECHOUEE");
    if (Weapon)
    {
        Weapon->MyPawn = Character;
        Weapon->AttributeOwner = Character;
        FillAmmo(Weapon);
    }
}

UClass* GetSidearmClass() // Economy.inl
{
    static UClass* Class = nullptr;
    if (!Class)
        Class = FindWeaponClass(kSidearm);
    return Class;
}

UClass* GetBotWeaponClass() // Bots.inl, si la boutique est vide
{
    static UClass* Class = nullptr;
    if (!Class)
        Class = FindWeaponClass(kPrimary);
    return Class;
}

void CreatePlayerInfo(AShooterPlayerController* PC); // MatchFlow.cpp
void FillAbilities(AShooterPlayerController* PC);    // MatchFlow.cpp
void RememberSpawn(AShooterPlayerController* PC, const FVector& Location, float Yaw); // MatchFlow.cpp
void InstallMatchHooks(bool bClient);                // MatchFlow.cpp

AActor* PickStart(AShooterPlayerController* PC, AActor* Default); // MatchFlow.cpp

APawn* ShooterGameMode::SpawnDefaultPawnFor(AShooterGameMode* _this, AShooterPlayerController* NewPlayer, AActor* StartSpot)
{
    CreatePlayerInfo(NewPlayer); // attribue aussi l'equipe
    StartSpot = PickStart(NewPlayer, StartSpot);

    AShooterPlayerState* PlayerState = NewPlayer->PlayerState->Cast<AShooterPlayerState>();
    AShooterGameState* GameState = _this->GameState->Cast<AShooterGameState>();

    APawn* Pawn = (APawn*)SpawnActor(_this->GetDefaultPawnClassForController(NewPlayer), StartSpot->GetTransform(), NewPlayer, ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);

    while (!Pawn)
    {
        auto PlayerStart = _this->ChoosePlayerStart(NewPlayer);
        if (PlayerStart)
            Pawn = (APawn*)SpawnActor(_this->GetDefaultPawnClassForController(NewPlayer), StartSpot->GetTransform(), NewPlayer, ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
    }

    // Les phases sont pilotees par MatchFlow.cpp, une fois le client pret.
    _this->OnPlayerSpawned.Process(Pawn);

    RememberSpawn(NewPlayer, Pawn->K2_GetActorLocation(), StartSpot->K2_GetActorRotation().Yaw);
    NewPlayer->CachedShooterCharacter = Pawn->Cast<AShooterCharacter>();
    Pawn->SetReplicateMovement(true); // sinon les autres joueurs ne recoivent jamais sa position
    PlayerState->PossessedCharacter = NewPlayer->CachedShooterCharacter;
    PlayerState->SpawnedCharacterState.SpawnedCharacter = NewPlayer->CachedShooterCharacter;
    PlayerState->SpawnedCharacterState.bIsAlive = true;
    PlayerState->OnRep_PossessedCharacter();
    PlayerState->OnRep_SpawnedCharacterState({});

    NewPlayer->PlayerViewTarget = Pawn;
    NewPlayer->OnRep_ViewTarget(nullptr);

    auto Equippables = NewPlayer->CachedShooterCharacter->StartingEquippableClasses;

    for (int i = 0; i < Equippables.Num(); i++)
    {
        TSubclassOf<AAresEquippable> EquippableClass = Equippables[i];
        if (!EquippableClass)
            continue;

        NewPlayer->CachedShooterCharacter->Inventory->AuthCreateAndAddEquippable(EquippableClass);
    }

    AAresEquippable* Melee = NewPlayer->CachedShooterCharacter->Inventory->ItemSlots[(uint8)EAresItemSlot::Melee]->Contents->Cast<AAresEquippable>();

    NewPlayer->CachedShooterCharacter->Inventory->OnRep_ItemSlots();
    NewPlayer->CachedShooterCharacter->OnInventoryItemsChanged();

    NewPlayer->CachedShooterCharacter->Inventory->SetDesiredEquippable(Melee, EEquipSpeed::Instant, EEquipSource::GrantEquippable);
    NewPlayer->CachedShooterCharacter->Inventory->CurrentEquippable = Melee;
    NewPlayer->CachedShooterCharacter->Inventory->CurrentEquippable->MyPawn = NewPlayer->CachedShooterCharacter;
    NewPlayer->CachedShooterCharacter->Inventory->EquippableChange.Timestamp.Character = NewPlayer->CachedShooterCharacter;
    NewPlayer->CachedShooterCharacter->Inventory->EquippableChange.Timestamp.RespawnNumber = 0;
    NewPlayer->CachedShooterCharacter->Inventory->EquippableChange.Timestamp.NetTimestamp = UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
    NewPlayer->CachedShooterCharacter->Inventory->EquippableChange.NewCurrentEquippable = Melee;
    NewPlayer->CachedShooterCharacter->Inventory->CurrentEquippable->AttributeOwner = NewPlayer->CachedShooterCharacter;
    NewPlayer->CachedShooterCharacter->Inventory->CurrentEquippable->ClientItemEquipped();
    NewPlayer->CachedShooterCharacter->Inventory->LatestDesiredEquippableSlot = EAresItemSlot::Melee;

    FPendingEquippableChange PendingChange;
    PendingChange.NewCurrentEquippable = Melee;
    PendingChange.Timestamp.Character = NewPlayer->CachedShooterCharacter;
    PendingChange.Timestamp.RespawnNumber = 0;
    PendingChange.Timestamp.NetTimestamp = UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());

    NewPlayer->CachedShooterCharacter->Inventory->PendingEquippableChanges.Add(PendingChange);
    NewPlayer->CachedShooterCharacter->Inventory->UpdatePendingEquippableChange(UGameplayStatics::GetTimeSeconds(UWorld::GetWorld()));
    NewPlayer->CachedShooterCharacter->Inventory->OnRep_EquippableChange();

    // La correction d'inventaire initiale part de NetDriver.cpp (SyncInventory), une
    // fois le pawn confirme par le client. Forcee ici avec l'index 0, elle etait
    // ignoree : le client n'accepte qu'un index superieur au sien.
    NewPlayer->CachedShooterCharacter->Inventory->ClientOnEquippableAdded(Melee);
    NewPlayer->CachedShooterCharacter->InputStateComponent->OnEquippableChanged(Melee);
    NewPlayer->CachedShooterCharacter->InputStateComponent->CurrentEquippableTarget = Melee;

    AShooterCharacter* Character = NewPlayer->CachedShooterCharacter;
    GiveWeapon(Character, kSidearm);

    Character->Inventory->OnRep_ItemSlots();
    Character->OnInventoryItemsChanged();
    FillAbilities(NewPlayer);
    return Pawn;
}

// Choix de l'agent : l'ecran est affiche par le client (AgentSelect.inl).
static const uint64 kAgentWait = 90000;
static std::unordered_map<AShooterPlayerController*, uint64> Waiting;     // connecte, depuis quand
static std::unordered_map<AShooterPlayerController*, std::string> Wanted; // choix recu
static std::unordered_map<AController*, UClass*> Agents;                  // personnage retenu

void (*HandleStartingNewPlayerOG)(AShooterGameMode* _this, AAresPlayerController* NewPlayer);
void ShooterGameMode::HandleStartingNewPlayer(AShooterGameMode* _this, AShooterPlayerController* NewPlayer)
{
    _this->bStartPlayersAsSpectators = false;
    NewPlayer->MatchID = L"88a1b12a-52ac-42b6-b443-a59bee67977e";
    if (AShooterPlayerState* PS = NewPlayer->PlayerState ? NewPlayer->PlayerState->Cast<AShooterPlayerState>() : nullptr)
    {
        if (PS->PlatformParticipantInfo.Subject.ToString().empty())
        {
            if (UPlatformPlayerManager* PPM = UPlatformPlayerManager::GetPlatformPlayerManager(UWorld::GetWorld()))
            {
                if (UPlatformPlayer* LocalPP = PPM->GetLocalPlatformPlayer())
                {
                    if (NewPlayer->IsLocalPlayerController())
                    {
                        PS->PlatformParticipantInfo.Subject = LocalPP->GetSubject();
                        PS->PlatformPlayer = LocalPP;
                        PS->ForceNetUpdate();
                    }
                }
            }
        }
    }
    if (Agents.find(NewPlayer) != Agents.end()) // choix deja fait
    {
        HandleStartingNewPlayerOG(_this, NewPlayer);
        return;
    }
    // Place the player controller at an actual team start immediately so the client camera never sits underground at (0,0,0) while waiting for agent spawn
    if (AActor* Spot = PickStart(NewPlayer, nullptr))
    {
        const FVector Loc = Spot->K2_GetActorLocation();
        const FRotator Rot = Spot->K2_GetActorRotation();
        NewPlayer->K2_SetActorLocationAndRotation(Loc, Rot, false, nullptr, true);
        NewPlayer->SetControlRotation(Rot);
        NewPlayer->ClientSetLocation(Loc, Rot);
        NewPlayer->PlayerViewTarget = Spot;
        NewPlayer->OnRep_ViewTarget(nullptr);
    }
    Waiting[NewPlayer] = GetTickCount64();
    AresLog("[Nihon][Match] Player connected, waiting for agent selection");
}

const char* AgentCode(int Index); // AgentSelect.inl

// Launch.cpp : une demande d'achat sans objet est un choix d'agent (voir SendAgent).
bool OnAgentChosen(UObject* Object, const void* Params)
{
    struct FChoice { UClass* Item; uint8 Index; uint8 Type; };
    const FChoice* Choice = (const FChoice*)Params;
    AShooterPlayerController* PC = Object ? Object->Cast<AShooterPlayerController>() : nullptr;
    if (!PC || !Choice || Choice->Item || Choice->Type != (uint8)EAresPurchasableType::Upgrade)
        return false;
    const char* Code = AgentCode(Choice->Index);
    AresLog("[Agent] choix recu: %s (%d), en attente=%d", Code ? Code : "?", (int)Choice->Index, (int)(Waiting.find(PC) != Waiting.end()));
    if (Code && Waiting.find(PC) != Waiting.end())
        Wanted[PC] = Code;
    return true;
}

static bool SetAgent(AShooterPlayerController* PC, const std::string& Code)
{
    UAresGameInstance* Game = UWorld::GetWorld()->OwningGameInstance->Cast<UAresGameInstance>();
    if (!Game || !Game->ContentIndexInstance)
        return false;
    for (auto& Pair : Game->ContentIndexInstance->ServiceIdToCharacter)
    {
        UCharacterDataAsset* Asset = Pair.Value().DataAsset;
        if (!Asset || Asset->GetName().find("NPE") != std::string::npos || Asset->DeveloperName.ToString() != Code)
            continue;
        UClass* Class = UKismetSystemLibrary::LoadClassAsset_Blocking(Asset->Character);
        if (!Class || !Class->DefaultObject || !Class->DefaultObject->IsA(AShooterCharacter::StaticClass()))
        {
            AresLog("[Agent] %s: personnage introuvable (%s)", Code.c_str(), Asset->Character.ObjectID.AssetPathName.GetRawString().c_str());
            return false;
        }
        PC->PlayerState->Cast<AShooterPlayerState>()->DesiredClass = Pair.Key();
        PC->PlayerState->ForceNetUpdate();
        Agents[PC] = Class;
        AresLog("[Agent] %s -> %s", Code.c_str(), Class->GetName().c_str());
        return true;
    }
    AresLog("[Agent] %s: fiche introuvable", Code.c_str());
    return false;
}

// Cree le personnage une fois l'agent choisi. Le deroulement de la partie attend deja
// qu'un personnage soit confirme par le client.
void TickAgentChoice() // MatchFlow.cpp
{
    if (Waiting.empty())
        return;
    UWorld* World = UWorld::GetWorld();
    AShooterGameMode* GameMode = World->AuthorityGameMode->Cast<AShooterGameMode>();
    std::unordered_map<AShooterPlayerController*, uint64> Still;
    std::vector<AShooterPlayerController*> Ready;
    for (UNetConnection* Connection : World->NetDriver->ClientConnections) // les joueurs partis sont oublies
    {
        AShooterPlayerController* PC = Connection && Connection->PlayerController ? Connection->PlayerController->Cast<AShooterPlayerController>() : nullptr;
        auto It = PC ? Waiting.find(PC) : Waiting.end();
        if (It == Waiting.end() || (PC->Pawn && PC->Pawn->IsA(AShooterCharacter::StaticClass())))
            continue;
        if (Wanted.find(PC) != Wanted.end() || GetTickCount64() - It->second > kAgentWait)
            Ready.push_back(PC);
        else
            Still[PC] = It->second;
    }
    Waiting = Still;
    for (AShooterPlayerController* PC : Ready)
    {
        const bool bChosen = Wanted.find(PC) != Wanted.end();
        if (!bChosen)
            AresLog("[Agent] pas de choix recu: Jett");
        if (!bChosen || !SetAgent(PC, Wanted[PC]))
            SetAgent(PC, "Wushu");
        Wanted.erase(PC);
        HandleStartingNewPlayerOG(GameMode, PC);
        AresLog("[Agent] personnage cree: %s", PC->Pawn ? PC->Pawn->GetName().c_str() : "AUCUN");
    }
}

// Le debut de la partie fait apparaitre tous les joueurs sans personnage : pas ceux qui choisissent.
static void* (*RestartPlayerOG)(void* _this, void* Controller, void* A, void* B);
static void* RestartPlayer(void* _this, void* Controller, void* A, void* B)
{
    if (Waiting.find((AShooterPlayerController*)Controller) != Waiting.end())
    {
        AresLog("[Agent] apparition reportee: le joueur choisit son agent");
        return nullptr;
    }
    return RestartPlayerOG(_this, Controller, A, B);
}

UClass* GetDefaultPawnClassForController(AShooterGameMode* _this, AController* InController)
{
    auto It = Agents.find(InController);
    return It != Agents.end() && It->second ? It->second : FindObject<UClass>(L"/Game/Characters/Wushu/Wushu_PC.Wushu_PC_C");
}


void ShooterGameMode::Init()
{
    Hooking::Hook<AShooterGameMode>(0x838 / 8, ReadyToStartMatch);
    Hooking::Hook<AShooterGameMode>(0x668 / 8, SpawnDefaultPawnFor);
    Hooking::Hook<AShooterGameMode>(0x698 / 8, HandleStartingNewPlayer, HandleStartingNewPlayerOG);
    InstallMatchHooks(false);
    Hooking::Hook<AShooterGameMode>(0x778 / 8, AGameMode::GetDefaultObj()->VTable[0x778 / 8]); // postlogin, fuck you riot..
    RestartPlayerOG = decltype(RestartPlayerOG)(AGameMode::GetDefaultObj()->VTable[0x7A8 / 8]);
    Hooking::Hook<AShooterGameMode>(0x7A8 / 8, RestartPlayer);
    Hooking::Hook<AShooterGameMode>(0x6A8 / 8, GetDefaultPawnClassForController);
}

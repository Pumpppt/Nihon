// Inclus par MatchFlow.cpp. Bots ennemis, entierement pilotes par le serveur.
//
// Le code de bots et de degats du jeu est retire de l'exe : ici le serveur cree les
// personnages, les deplace, leur fait viser et tirer, et calcule les degats des deux cotes.
// Nombre de bots : fichier Ares_Bots.txt a cote de l'exe (0 a 5), 3 par defaut.

UClass* GetBotWeaponClass(); // ShooterGameMode.cpp

// Bot customization hooks (implemented in Nihon/Server/GameServer.cpp, stubbed in NihonClient)
int Nihon_GetBotCount();
const char* Nihon_GetBotName(int index);
const char* Nihon_GetBotAgentCode(int index);
bool Nihon_GetBotCustomSpawn(int index, float& outNormX, float& outNormY);
bool Nihon_GetBotCustomGoal(int index, float& outNormX, float& outNormY);
void Nihon_UpdateBotLivePos(int index, float normX, float normY, bool alive);
bool Nihon_WorldToMinimapUV(float wx, float wy, float& outU, float& outV);
bool Nihon_MinimapUVToWorld(float u, float v, float& outWx, float& outWy);
void Nihon_SyncBotNamesToBackend();

struct FMapWorldBounds {
    bool Valid = false;
    float MinX = -6000.f, MaxX = 6000.f;
    float MinY = -6000.f, MaxY = 6000.f;
};
static FMapWorldBounds g_BotMapBounds;

static void ComputeBotMapBounds(const std::vector<FVector>& Points)
{
    if (Points.empty()) return;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const FVector& P : Points) {
        if (P.X < minX) minX = P.X;
        if (P.X > maxX) maxX = P.X;
        if (P.Y < minY) minY = P.Y;
        if (P.Y > maxY) maxY = P.Y;
    }
    if (maxX - minX < 1000.f) { minX -= 2500.f; maxX += 2500.f; }
    if (maxY - minY < 1000.f) { minY -= 2500.f; maxY += 2500.f; }
    const float padX = (maxX - minX) * 0.12f;
    const float padY = (maxY - minY) * 0.12f;
    g_BotMapBounds.MinX = minX - padX;
    g_BotMapBounds.MaxX = maxX + padX;
    g_BotMapBounds.MinY = minY - padY;
    g_BotMapBounds.MaxY = maxY + padY;
    g_BotMapBounds.Valid = true;
}

static FVector NormToWorld(float nx, float ny, float fallbackZ)
{
    if (nx < 0.f) nx = 0.f; else if (nx > 1.f) nx = 1.f;
    if (ny < 0.f) ny = 0.f; else if (ny > 1.f) ny = 1.f;
    float wx = 0.f, wy = 0.f;
    if (Nihon_MinimapUVToWorld(nx, ny, wx, wy))
        return FVector(wx, wy, fallbackZ);
    wx = g_BotMapBounds.MinX + nx * (g_BotMapBounds.MaxX - g_BotMapBounds.MinX);
    wy = g_BotMapBounds.MinY + ny * (g_BotMapBounds.MaxY - g_BotMapBounds.MinY);
    return FVector(wx, wy, fallbackZ);
}

static void WorldToNorm(const FVector& p, float& nx, float& ny)
{
    if (Nihon_WorldToMinimapUV(p.X, p.Y, nx, ny))
        return;
    if (!g_BotMapBounds.Valid) { nx = 0.5f; ny = 0.5f; return; }
    const float dx = max(1.f, g_BotMapBounds.MaxX - g_BotMapBounds.MinX);
    const float dy = max(1.f, g_BotMapBounds.MaxY - g_BotMapBounds.MinY);
    nx = (p.X - g_BotMapBounds.MinX) / dx;
    ny = (p.Y - g_BotMapBounds.MinY) / dy;
    if (nx < 0.f) nx = 0.f; else if (nx > 1.f) nx = 1.f;
    if (ny < 0.f) ny = 0.f; else if (ny > 1.f) ny = 1.f;
}

static bool ResolveBotAgent(int Index, UClass*& OutPawnClass, FGuid& OutGuid)
{
    OutPawnClass = nullptr;
    OutGuid = FGuid(0xadd6443a, 0x41bde414, 0xf6ade58d, 0x267f4e95); // Jett fallback
    const char* Code = Nihon_GetBotAgentCode(Index);
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World && World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    if (Game && Game->ContentIndexInstance && Code && *Code)
    {
        for (auto& Pair : Game->ContentIndexInstance->ServiceIdToCharacter)
        {
            UCharacterDataAsset* Asset = Pair.Value().DataAsset;
            if (!Asset || Asset->GetName().find("NPE") != std::string::npos)
                continue;
            if (Asset->DeveloperName.ToString() == Code)
            {
                OutGuid = Pair.Key();
                UClass* Loaded = UKismetSystemLibrary::LoadClassAsset_Blocking(Asset->Character);
                if (Loaded && Loaded->DefaultObject && Loaded->DefaultObject->IsA(AShooterCharacter::StaticClass()))
                    OutPawnClass = Loaded;
                return true;
            }
        }
    }
    if (!OutPawnClass)
        OutPawnClass = FindObject<UClass>(L"/Game/Characters/Wushu/Wushu_PC.Wushu_PC_C");
    return OutPawnClass != nullptr;
}

static float Random(float Min, float Max) { return Min + (Max - Min) * (rand() / (float)RAND_MAX); }

#include "BotShop.inl"

struct FBot
{
    int Index = 0;
    AAIController* AI = nullptr;
    AShooterCharacter* Pawn = nullptr;
    bool bDead = false;
    FVector Goal;
    std::vector<FVector> Path;
    size_t Step = 0;
    float HalfHeight = 88.f;
    float Yaw = 0.f;
    AShooterPlayerController* Target = nullptr;
    FVector LastSeen;
    bool bSearching = false;
    uint64 NextLook = 0, NextShot = 0, NextGoal = 0;
    int Burst = 0;
    const FGunInfo* Gun = &Guns[0];
    int Ammo = 0;
    uint64 ReloadUntil = 0, CoverUntil = 0, StrafeUntil = 0;
    uint64 AlertUntil = 0;     // ennemi annonce ou entendu en LastSeen
    float StrafeSide = 1.f;
    float HoldYaw = 1000.f;    // angle surveille a l'arret, 1000 = a calculer
    bool bFlank = false, bRetreated = false;
    bool bFiring = false; // effet de tir en cours chez le client
    FEffectID FireID{};
    uint64 FireStopAt = 0;
    uint64 BlindUntil = 0;
    uint64 FragileUntil = 0; // acide de Viper : balles deux fois plus fortes
    uint64 NearsightUntil = 0; // oeil de Reyna : ne voit qu'a 6 m
    uint64 SlowedUntil = 0, IceUntil = 0; // Sage : zone qui ralentit, mur a casser
    uint64 HeldUntil = 0, DazedUntil = 0; // fil de Cypher : retenu, puis sonne
    uint64 VulnerableUntil = 0; // robot d'alarme de Killjoy : tous les degats doubles
    uint64 DetainedUntil = 0;   // ultime de Killjoy : ne peut plus rien faire
    AAresEquippable* StowedGun = nullptr; // son arme, rangee pendant ce temps
    uint64 FlungAt = 0;         // ultime de Breach : en l'air depuis
    float FlungSpeed = 0.f;
    FVector FlungFrom;          // ses pieds au depart
    uint64 NextAbility = 0;     // prochaine utilisation de sort du bot
    int AbilityUses = 0;
};
static const float kFlungGravity = 1600.f;
static std::vector<FBot> Bots;
static std::unordered_map<AShooterPlayerController*, int> RoundKills;
static std::unordered_map<AShooterPlayerController*, bool> DeadPlayers;
static std::unordered_map<UObject*, bool> FiringWeapons; // armes dont la gachette est tenue
static bool bBotsBroken = false;
static uint64 SpawnBotsAt = 0;

static int Carrier = -1; // bot qui porte le spike
static AAresEquippable* BotSpike = nullptr;    // cache tant qu'il est porte
static AAresEquippable* GroundSpike = nullptr; // le meme, quand il est au sol

static float Distance2D(const FVector& A, const FVector& B) { return sqrtf((A.X - B.X) * (A.X - B.X) + (A.Y - B.Y) * (A.Y - B.Y)); }

static bool IsIced(const FVector& From, const FVector& To, AActor* A, AActor* B); // Thorne.inl : mur de Sage
static bool IsClear(const FVector& From, const FVector& To, AActor* A, AActor* B)
{
    if (IsIced(From, To, A, B))
        return false;
    TArray<AActor*> Ignored;
    if (A)
        Ignored.Add(A);
    if (B)
        Ignored.Add(B);
    FHitResult Hit{};
    return !UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), From, To, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f);
}

// --- Vie et degats ------------------------------------------------------------
static UDamageSectionComponent* GetSection(AShooterCharacter* Character, EDamageSectionType Type)
{
    if (Character->DamageHandler)
        for (UDamageSectionComponent* Section : Character->DamageHandler->DamageSections)
            if (Section && Section->Type == Type)
                return Section;
    for (UDamageSectionComponent* Section : GetObjectsOfClass<UDamageSectionComponent>())
        if (Section->Outer == Character && Section->Type == Type)
            return Section;
    return nullptr;
}

static void SetLife(UDamageSectionComponent* Section, float Life)
{
    Section->AuthSetLife(Life);
    if (Section->Life == Life)
        return;
    Section->Life = Life;
    Section->OnRep_Life();
}

// Rend vrai si le coup est mortel. Un joueur n'est jamais mis a zero : sa mort "native"
// n'a pas de suite dans cet exe et le laisserait sans personnage. La manche se finit.
static bool SavedByUltimate(AShooterCharacter* Character); // Abilities.inl
static bool IsUntouchable(AShooterCharacter* Character);
static bool IsShade(AShooterCharacter* Character); // Omen.inl
static void HurtShade(AShooterCharacter* Character, float Damage);
static float AbsorbBlood(AShooterCharacter* Character, float Damage); // Reyna.inl
static bool IsVanished(AShooterCharacter* Character);
static void OnReynaKill(AShooterPlayerController* PC, AShooterCharacter* Victim);
static bool bShieldHit = false; // le dernier coup a touche le bouclier
// Rapport de combat, Report.inl. Zone : 0 corps, 1 tete, 2 jambes, -1 sort.
static void ReportDamage(AShooterPlayerController* PC, APlayerState* Enemy, bool bDealt, float Damage, int Zone, UObject* Weapon, bool bKill);
static void ReportDeath(AShooterPlayerController* PC);

static bool Hurt(AShooterCharacter* Character, float Damage, bool bPlayer)
{
    bShieldHit = false;
    if (bPlayer && IsUntouchable(Character)) // Phoenix ou Omen en train de revenir
        return false;
    if (bPlayer && IsShade(Character))
    {
        HurtShade(Character, Damage);
        return false;
    }
    UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
    if (!Health)
    {
        AresLog("[Degats] %s: pas de section de vie", Character->GetName().c_str());
        return false;
    }
    UDamageSectionComponent* Shield = GetSection(Character, EDamageSectionType::Shield);
    if (Shield && Shield->Life > 0.f)
    {
        const float Absorbed = min(Shield->Life, floorf(Damage * 0.66f));
        SetLife(Shield, Shield->Life - Absorbed);
        Damage -= Absorbed;
        bShieldHit = true;
        AresLog("[Degats] %s: bouclier absorbe %.0f, reste %.0f", Character->GetName().c_str(), Absorbed, Shield->Life);
    }
    if (bPlayer)
        Damage = AbsorbBlood(Character, Damage);
    const float Before = Health->Life;
    float After = max(0.f, Before - Damage);
    if (bPlayer && After >= 1.f && After < 2.f) // 1 veut dire "mort" pour le client du joueur
        After = 2.f;
    if (bPlayer && After < 1.f && SavedByUltimate(Character))
    {
        SetLife(Health, Health->MaximumLife);
        Character->ForceNetUpdate();
        return false;
    }
    SetLife(Health, bPlayer && After < 1.f ? 1.f : After);
    Character->ForceNetUpdate();
    AresLog("[Degats] %s: %.0f -> %.0f%s", Character->GetName().c_str(), Before, After, After < 1.f ? " (mort)" : "");
    return After < 1.f;
}

// Type de degats de l'arme : il porte le son de touche et l'icone du kill.
static UClass* FindDamageType(UObject* Weapon)
{
    static std::unordered_map<UClass*, UClass*> Known;
    if (!Weapon)
        return nullptr;
    auto It = Known.find(Weapon->Class);
    if (It != Known.end())
        return It->second;

    std::string Wanted = Weapon->Class->GetName();
    if (Wanted.size() > 2 && Wanted.substr(Wanted.size() - 2) == "_C")
        Wanted.resize(Wanted.size() - 2);
    UClass* Found = nullptr;
    int Count = 0;
    for (UClass* Class : GetObjectsOfClass<UClass>())
    {
        if (!Class->DefaultObject || !Class->DefaultObject->IsA(UShooterDamageType::StaticClass()))
            continue;
        ++Count;
        const std::string Path = ((UShooterDamageType*)Class->DefaultObject)->Equippable.ObjectID.AssetPathName.GetRawString();
        if (!Found && Path.find("/" + Wanted + ".") != std::string::npos)
            Found = Class;
    }
    AresLog("[Degats] type de degats pour %s: %s (%d types)", Wanted.c_str(), NameOf(Found).c_str(), Count);
    return Known[Weapon->Class] = Found;
}

// Message reseau d'origine : il declenche chez le client le marqueur, le son de touche,
// l'indication de direction et, si le coup est mortel, la mort du personnage.
static void NotifyHit(AShooterCharacter* Victim, AController* Instigator, AShooterCharacter* Attacker, UObject* Weapon, float Damage, bool bHead, bool bKilled, const FVector& At, const FVector& Dir, bool bClientsOnly = false)
{
    if (!Victim->DamageHandler)
        return;
    if (bKilled && !bClientsOnly) // tant que cette date n'est pas ecrite, le client laisse le corps "vivant"
        Victim->ServerCosmeticDeathTimestamp = 0.f;

    FNetworkedPointDamageResponseData Data{};
    Data.DamageTaken = Data.DamageDealt = Damage;
    Data.bDamageKilledTarget = bKilled;
    Data.EventInstigator = Instigator;
    Data.EventInstigatorPawn = Attacker;
    Data.DamageCauser = Weapon ? Weapon->Cast<AActor>() : nullptr;
    Data.DamageType = FindDamageType(Weapon);
    if (UDamageSectionComponent* Health = GetSection(Victim, EDamageSectionType::Health))
        Data.DamagedComponents.Add(Health);
    if (UDamageSectionComponent* Shield = bShieldHit ? GetSection(Victim, EDamageSectionType::Shield) : nullptr)
        Data.DamagedComponents.Add(Shield);
    Data.RegionalDamage = bHead ? EAresRegionalDamage::RegionalDamage_Headshot : EAresRegionalDamage::RegionalDamage_Normal;
    Data.DamagedComponent = Victim->Mesh;
    static const FName Chest(L"Spine4");
    Data.DamagedBone = bHead && Victim->HeadDamageBoneNames.Num() > 0 ? Victim->HeadDamageBoneNames[0] : Chest;
    Data.FalloffMultiplier = 1.f;
    Data.DamageDirection.X = Dir.X;
    Data.DamageDirection.Y = Dir.Y;
    Data.DamageDirection.Z = Dir.Z;
    Data.DamageImpactLocation.X = At.X;
    Data.DamageImpactLocation.Y = At.Y;
    Data.DamageImpactLocation.Z = At.Z;
    Data.DamageImpactNormal.X = -Dir.X;
    Data.DamageImpactNormal.Y = -Dir.Y;
    Data.DamageImpactNormal.Z = -Dir.Z;
    if (!bClientsOnly)
    {
        Victim->DamageHandler->NotifyDamage_Point(Data);
        return;
    }
    // Mort d'un joueur : chaque client joue la mort du jeu, mais pas le serveur, qui n'a plus le
    // code pour le faire revenir. Seul le message part (CallRemoteFunction, case 73).
    UFunction* Function = Victim->DamageHandler->Class->FindFunction("NotifyDamage_Point");
    if (Function)
        (*(bool (***)(UObject*, UFunction*, void*, void*, void*))Victim->DamageHandler)[73](Victim->DamageHandler, Function, &Data, nullptr, nullptr);
    AresLog("[Mort] %s: mort du jeu envoyee aux clients=%d", Victim->GetName().c_str(), (int)(Function != nullptr));
}

// Tableau des scores (Tab). Totaux gardes ici puis ecrits en entier : si le jeu
// compte aussi de son cote, rien n'est double.
struct FTally { int Kills = 0, Deaths = 0, Score = 0; };
static std::unordered_map<AShooterPlayerState*, FTally> Tallies;

static void ShowTally(AShooterPlayerState* State)
{
    const FTally& Tally = Tallies[State];
    if (UBasicCombatStatsComponent* Stats = State->BasicCombatStatsComponent)
    {
        Stats->AggregateKills = max(Stats->AggregateKills, Tally.Kills);
        Stats->AggregateDeaths = max(Stats->AggregateDeaths, Tally.Deaths);
    }
    if (State->PlayerScoreComponent && State->PlayerScoreComponent->Score < Tally.Score)
    {
        State->PlayerScoreComponent->Score = Tally.Score;
        State->PlayerScoreComponent->OnRep_Score();
    }
}

static void AddTally(APlayerState* Entry, int Kills, int Deaths, int Score)
{
    AShooterPlayerState* State = Entry ? Entry->Cast<AShooterPlayerState>() : nullptr;
    if (!State)
        return;
    FTally& Tally = Tallies[State];
    Tally.Kills += Kills;
    Tally.Deaths += Deaths;
    Tally.Score += Score;
    if (UBasicCombatStatsComponent* Stats = State->BasicCombatStatsComponent)
        if (!Stats->bReplicates)
            Stats->SetIsReplicated(true);
    if (State->PlayerScoreComponent && !State->PlayerScoreComponent->bReplicates)
        State->PlayerScoreComponent->SetIsReplicated(true);
    ShowTally(State);
    State->ForceNetUpdate();
    if (Kills || Deaths)
        AresLog("[Score] %s: %d/%d score=%d (statistiques=%d, score=%d)", State->GetName().c_str(), Tally.Kills, Tally.Deaths, Tally.Score, (int)(State->BasicCombatStatsComponent != nullptr), (int)(State->PlayerScoreComponent != nullptr));
}

static bool IsPlayerDead(AShooterPlayerController* PC) { return DeadPlayers.count(PC) != 0; }

static void ResetTallies() // nouvelle partie
{
    for (auto& Pair : Tallies)
    {
        if (UBasicCombatStatsComponent* Stats = Pair.first->BasicCombatStatsComponent)
            Stats->AggregateKills = Stats->AggregateDeaths = 0;
        if (Pair.first->PlayerScoreComponent)
            Pair.first->PlayerScoreComponent->Score = 0;
        Pair.first->ForceNetUpdate();
    }
    Tallies.clear();
}

static void HealPlayers()
{
    DeadPlayers.clear();
    for (AShooterPlayerController* PC : GetPlayers())
        if (UDamageSectionComponent* Health = GetSection(PC->CachedShooterCharacter, EDamageSectionType::Health))
            if (Health->Life < Health->MaximumLife)
                SetLife(Health, Health->MaximumLife);
}

// --- Equipe -------------------------------------------------------------------
static EAresTeamRole BotRole()
{
    AShooterGameState* GameState = GetGameState();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    return GameState && !Players.empty() && GetPlayerRole(GameState, Players[0]) == EAresTeamRole::Defender ? EAresTeamRole::Attacker : EAresTeamRole::Defender;
}

static void CountBots(int* Alive, int* Total) // [0] attaque, [1] defense
{
    if (bBotsBroken)
        return;
    const int Side = BotRole() == EAresTeamRole::Defender;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn)
            continue;
        ++Total[Side];
        Alive[Side] += !Bot.bDead;
    }
}

static int WantedBots()
{
    return Nihon_GetBotCount();
}

// --- Chemins ------------------------------------------------------------------
static bool FindPath(const FVector& From, const FVector& To, AActor* Pawn, std::vector<FVector>& Out)
{
    static UObject* System = (UObject*)UNavigationSystemV1::GetDefaultObj();
    static UFunction* Function = System ? System->Class->FindFunction("FindPathToLocationSynchronously") : nullptr;
    if (!Function)
        return false;
    struct
    {
        UObject* World;
        FVector Start, End;
        AActor* Context;
        UClass* Filter;
        UNavigationPath* Result;
    } Parms{ UWorld::GetWorld(), From, To, Pawn, nullptr, nullptr };
    static_assert(sizeof(Parms) == 0x38, "FindPathToLocationSynchronously");
    System->ProcessEvent(Function, &Parms);
    if (!Parms.Result || Parms.Result->PathPoints.Num() < 2)
        return false;
    Out.clear();
    for (int i = 1; i < Parms.Result->PathPoints.Num(); i++)
        Out.push_back(Parms.Result->PathPoints[i]);
    return Distance2D(Out.back(), To) < 400.f; // chemin partiel refuse
}

struct FSite { FVector Center; UUsableComponent* Usable; };
struct FPlan { std::vector<FSite> Sites; int Target = 0; }; // Target : site choisi en attaque
static FPlan Plan;
static std::vector<FSite> GetSites()
{
    std::vector<FSite> Sites;
    for (UUsableComponent* Usable : GetObjectsOfClass<UUsableComponent>())
    {
        AActor* Owner = Usable->GetOwner();
        if (!Owner || Owner->GetName().find("Default__") == 0 || Owner->GetName().find("BombDestination") == std::string::npos)
            continue;
        Sites.push_back({ Owner->K2_GetActorLocation(), Usable });
    }
    return Sites;
}

// Un endroit ou un personnage tient debout, a portee du centre.
static bool FindSpot(const FVector& Center, float Radius, FVector& Out)
{
    for (int Try = 0; Try < 40; Try++)
    {
        const float Angle = Random(0.f, 6.2831f), Length = Radius * sqrtf(Random(0.05f, 1.f));
        const FVector At(Center.X + cosf(Angle) * Length, Center.Y + sinf(Angle) * Length, Center.Z + 100.f);
        FVector Floor;
        if (!FindFloor(At, nullptr, nullptr, Floor) || fabsf(Floor.Z - Center.Z) > 250.f)
            continue;
        const FVector Chest(Floor.X, Floor.Y, Floor.Z + 90.f);
        bool bFree = IsClear(FVector(Floor.X, Floor.Y, Floor.Z + 10.f), FVector(Floor.X, Floor.Y, Floor.Z + 200.f), nullptr, nullptr);
        for (int Side = 0; bFree && Side < 8; Side++)
            bFree = IsClear(Chest, FVector(Chest.X + cosf(Side * 0.7854f) * 60.f, Chest.Y + sinf(Side * 0.7854f) * 60.f, Chest.Z), nullptr, nullptr);
        if (!bFree)
            continue;
        Out = Floor;
        return true;
    }
    return false;
}

// --- Apparition ---------------------------------------------------------------
static void RemoveBotPawn(FBot& Bot)
{
    AShooterCharacter* Pawn = Bot.Pawn;
    Bot.Pawn = nullptr;
    if (!Pawn || Pawn->bActorIsBeingDestroyed)
        return;
    std::vector<AActor*> Items;
    if (Pawn->Inventory)
        for (UItemSlot* Slot : Pawn->Inventory->ItemSlots)
            if (Slot && Slot->Contents)
                Items.push_back(Slot->Contents);
    if (Bot.AI)
        Bot.AI->UnPossess();
    Pawn->K2_DestroyActor();
    for (AActor* Item : Items)
        if (!Item->bActorIsBeingDestroyed)
            Item->K2_DestroyActor();
}

static bool CreateBotController(FBot& Bot, int Index, const FVector& At)
{
    if (Bot.AI)
        return true;
    UClass* Class = AAresBotController::StaticClass();
    if (!Class)
        Class = AAIController::StaticClass();
    ((AAIController*)Class->DefaultObject)->bWantsPlayerState = 1; // lu a la creation
    AActor* Actor = SpawnActor(Class, At, FRotator(), nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    Bot.AI = Actor ? Actor->Cast<AAIController>() : nullptr;
    if (!Bot.AI)
    {
        AresLog("[Bot] %d: controleur ECHEC (%s)", Index, NameOf(Class).c_str());
        return false;
    }
    if (!Bot.AI->PlayerState)
    {
        AActor* State = SpawnActor(GetGameMode()->PlayerStateClass, At, FRotator(), Bot.AI, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        Bot.AI->PlayerState = State ? State->Cast<APlayerState>() : nullptr;
    }
    AShooterPlayerState* State = Bot.AI->PlayerState ? Bot.AI->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    AresLog("[Bot] %d: controleur=%s fiche=%s equipe=%s", Index, Bot.AI->GetName().c_str(), NameOf(Bot.AI->PlayerState).c_str(), State ? NameOf(State->TeamComponent).c_str() : "None");
    if (!State)
        return false;

    static const wchar_t* BotSubjects[] = {
        L"00000000-0000-0000-0000-0000000000b1",
        L"00000000-0000-0000-0000-0000000000b2",
        L"00000000-0000-0000-0000-0000000000b3",
        L"00000000-0000-0000-0000-0000000000b4",
        L"00000000-0000-0000-0000-0000000000b5"
    };
    const char* cfgName = Nihon_GetBotName(Index);
    std::wstring wBotName;
    if (cfgName && *cfgName) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, cfgName, -1, nullptr, 0);
        if (wlen > 1) {
            wBotName.resize((size_t)wlen - 1);
            MultiByteToWideChar(CP_UTF8, 0, cfgName, -1, wBotName.data(), wlen - 1);
        }
    }
    if (wBotName.empty()) wBotName = L"Bot";
    State->PlayerNamePrivate = FString(wBotName.c_str());
    State->PlatformParticipantInfo.Subject = FString(BotSubjects[Index % 5]);
    State->bIsABot = 1;
    State->PlayerId = 9000 + Index;
    UClass* DummyClass = nullptr;
    FGuid AgentGuid{};
    ResolveBotAgent(Index, DummyClass, AgentGuid);
    State->DesiredClass = AgentGuid;
    if (UBombTeamComponent* Mine = State->TeamComponent ? State->TeamComponent->Cast<UBombTeamComponent>() : nullptr)
    {
        FAresTeamInfo* Info = FindTeam(GetGameState(), BotRole());
        UBombTeamComponent* Side = Info ? Info->Team->Cast<UBombTeamComponent>() : nullptr;
        Mine->Team = Side ? Side->Team : EAresTeam::AresTeam_Blue;
        Mine->SetIsReplicated(true);
        Mine->OnRep_TeamChanged();
    }
    State->SetReplicates(true);
    State->ForceNetUpdate();
    return true;
}

extern bool bArmingBot; // AresInventory.cpp
static void HoldItem(AShooterCharacter* Pawn, AAresEquippable* Gun);
static void EquipBot(FBot& Bot, UClass* Class)
{
    AShooterCharacter* Pawn = Bot.Pawn;
    UAresInventory* Inventory = Pawn->Inventory;
    if (!Inventory || !Class)
        return;
    TSubclassOf<AAresEquippable> Wanted = Class;
    bArmingBot = true;
    AAresEquippable* Gun = Inventory->AuthCreateAndAddEquippable(Wanted);
    bArmingBot = false;
    AresLog("[Bot]   arme=%s", NameOf(Gun).c_str());
    if (!Gun)
        return;
    Gun->MyPawn = Pawn;
    Gun->AttributeOwner = Pawn;
    Inventory->OnRep_ItemSlots();
    Pawn->OnInventoryItemsChanged();
    HoldItem(Pawn, Gun);
}

static void HoldItem(AShooterCharacter* Pawn, AAresEquippable* Gun) // met en main un objet deja porte
{
    UAresInventory* Inventory = Pawn->Inventory;
    // Meme suite que pour un joueur (SpawnDefaultPawnFor).
    const float Now = UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
    Inventory->SetDesiredEquippable(Gun, EEquipSpeed::Instant, EEquipSource::GrantEquippable);
    Inventory->CurrentEquippable = Gun;
    FPendingEquippableChange Change;
    Change.NewCurrentEquippable = Gun;
    Change.Timestamp.Character = Pawn;
    Change.Timestamp.RespawnNumber = 0;
    Change.Timestamp.NetTimestamp = Now;
    Inventory->EquippableChange = Change;
    Inventory->LatestDesiredEquippableSlot = Gun->EquippableSlot;
    Inventory->PendingEquippableChanges.Add(Change);
    Inventory->UpdatePendingEquippableChange(Now);
    Inventory->OnRep_EquippableChange();
}

static bool SpawnBot(FBot& Bot, int Index, const FVector& Floor)
{
    RemoveBotPawn(Bot);
    if (!CreateBotController(Bot, Index, Floor))
        return false;

    AAIController* AI = Bot.AI;
    Bot = FBot();
    Bot.AI = AI;
    Bot.Index = Index;
    Bot.Yaw = Random(-180.f, 180.f);
    Bot.Goal = Floor;

    UClass* Class = nullptr;
    FGuid AgentGuid{};
    ResolveBotAgent(Index, Class, AgentGuid);
    if (!Class)
        Class = FindObject<UClass>(L"/Game/Characters/Wushu/Wushu_PC.Wushu_PC_C");
    AActor* Actor = Class ? SpawnActor(Class, FVector(Floor.X, Floor.Y, Floor.Z + 100.f), FRotator(0.f, Bot.Yaw, 0.f), AI, ESpawnActorCollisionHandlingMethod::AlwaysSpawn) : nullptr;
    AShooterCharacter* Pawn = Actor ? Actor->Cast<AShooterCharacter>() : nullptr;
    if (!Pawn)
    {
        AresLog("[Bot] %d: personnage ECHEC", Index);
        return false;
    }
    Bot.Pawn = Pawn;
    // Vaut 0 par defaut, ce que le client lit comme "deja mort" : il anime le bot couche.
    Pawn->ServerCosmeticDeathTimestamp = -1.f;
    Pawn->bAIControlled = true;
    if (Pawn->Controller != AI)
        AI->Possess(Pawn);
    if (Pawn->Controller != AI) // au cas ou la prise de controle serait retiree aussi
    {
        Pawn->Controller = AI;
        AI->Pawn = Pawn;
    }
    if (!Pawn->PlayerState)
        Pawn->PlayerState = AI->PlayerState;
    AresLog("[Bot] %d: personnage=%s controleur=%d fiche=%d", Index, Pawn->GetName().c_str(), (int)(Pawn->Controller == AI), (int)(Pawn->PlayerState == AI->PlayerState));

    if (Pawn->CapsuleComponent)
        Bot.HalfHeight = Pawn->CapsuleComponent->GetScaledCapsuleHalfHeight();
    if (Pawn->CharacterMovement) // le deplacement est calcule ici
        Pawn->CharacterMovement->SetComponentTickEnabled(false);

    AShooterPlayerState* State = AI->PlayerState->Cast<AShooterPlayerState>();
    // Always re-apply configured bot name & agent GUID each round
    {
        const char* cfgName = Nihon_GetBotName(Index);
        std::wstring wBotName;
        if (cfgName && *cfgName) {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, cfgName, -1, nullptr, 0);
            if (wlen > 1) {
                wBotName.resize((size_t)wlen - 1);
                MultiByteToWideChar(CP_UTF8, 0, cfgName, -1, wBotName.data(), wlen - 1);
            }
        }
        if (wBotName.empty()) wBotName = L"Bot";
        State->PlayerNamePrivate = FString(wBotName.c_str());
        State->DesiredClass = AgentGuid;
    }
    State->PossessedCharacter = Pawn;
    State->SpawnedCharacterState.SpawnedCharacter = Pawn;
    State->SpawnedCharacterState.bIsAlive = true;
    State->OnRep_PossessedCharacter();
    State->OnRep_SpawnedCharacterState({});
    Pawn->UpdateTeam();

    const FBotWallet& Wallet = Wallets[Index];
    UClass* Weapon = Wallet.Primary ? Wallet.Primary : Wallet.Secondary ? Wallet.Secondary : GetSidearmClass();
    if (const FGunInfo* Info = Weapon ? FindGun(Weapon->GetName()) : nullptr)
        Bot.Gun = Info;
    Bot.Ammo = Bot.Gun->Mag;
    EquipBot(Bot, Weapon ? Weapon : GetBotWeaponClass());
    if (Wallet.Shield > 0.f)
        SetShield(Pawn, Wallet.Shield);
    Pawn->SetReplicateMovement(true);
    Pawn->ForceNetUpdate();
    State->ForceNetUpdate();
    UDamageSectionComponent* Health = GetSection(Pawn, EDamageSectionType::Health);
    AresLog("[Bot] %d pret en (%.0f %.0f %.0f), vie=%.0f, equipe=%s", Index, Floor.X, Floor.Y, Floor.Z, Health ? Health->Life : -1.f, State->TeamComponent ? State->TeamComponent->GetTeamName().ToString().c_str() : "?");
    return true;
}

// Points de depart de l'attaque, pour les bots.
static std::vector<FVector> AttackStarts()
{
    std::vector<FVector> Spots;
    for (AShooterTeamStart* Start : GetObjectsOfClass<AShooterTeamStart, true>())
    {
        if (Start->GetName().find("Default__") == 0 || Start->bActorIsBeingDestroyed || !Start->RoleComponent || Start->RoleComponent->TeamRole != EAresTeamRole::Attacker)
            continue;
        const FVector At = Start->K2_GetActorLocation();
        FVector Floor(At.X, At.Y, At.Z - 88.f);
        FindFloor(At, Start, nullptr, Floor);
        Spots.push_back(Floor);
    }
    return Spots;
}

static void SpawnBots()
{
    Nihon_SyncBotNamesToBackend();
    AShooterGameState* GameState = GetGameState();
    const int Count = WantedBots();
    const bool bAttack = BotRole() == EAresTeamRole::Attacker;
    RoundKills.clear();
    Carrier = -1;
    BotSpike = GroundSpike = nullptr;
    LoadShopGuns(GameState);

    // Un bot survivant garde ses armes et ce qu'il reste de son bouclier.
    for (int i = 0; i < Count; i++)
    {
        FBotWallet& Wallet = Wallets[i];
        const bool bSurvived = !bFreshLoadout && i < (int)Bots.size() && Bots[i].Pawn && !Bots[i].bDead;
        UDamageSectionComponent* Shield = bSurvived ? GetSection(Bots[i].Pawn, EDamageSectionType::Shield) : nullptr;
        Wallet.Shield = Shield ? Shield->Life : 0.f;
        if (!bSurvived)
            Wallet.Primary = Wallet.Secondary = nullptr;
    }
    const EBuy Buy = PlanBuy(GameState, Count);
    for (int i = 0; i < Count; i++)
        BuyForBot(GameState, i, Buy);
    while ((int)Bots.size() > Count) // le nombre a baisse
    {
        RemoveBotPawn(Bots.back());
        if (Bots.back().AI)
            Bots.back().AI->K2_DestroyActor();
        Bots.pop_back();
    }
    Bots.resize(Count);
    const std::vector<FSite> Sites = GetSites();
    AresLog("[Bot] creation de %d bots, %d sites", Count, (int)Sites.size());
    if (Sites.empty())
        return;
    Plan.Sites = Sites; // ordre melange : l'effectif de chaque site change d'une manche a l'autre
    for (size_t i = Plan.Sites.size(); i > 1; i--)
        std::swap(Plan.Sites[i - 1], Plan.Sites[rand() % i]);
    Plan.Target = rand() % (int)Plan.Sites.size();
    // Compute real map world bounds from all team starts & bomb sites for minimap placement
    {
        std::vector<FVector> BoundPts;
        for (const FSite& S : Sites) BoundPts.push_back(S.Center);
        for (AShooterTeamStart* Start : GetObjectsOfClass<AShooterTeamStart, true>()) {
            if (Start && Start->GetName().find("Default__") != 0 && !Start->bActorIsBeingDestroyed)
                BoundPts.push_back(Start->K2_GetActorLocation());
        }
        ComputeBotMapBounds(BoundPts);
    }
    const std::vector<FVector> Starts = bAttack ? AttackStarts() : std::vector<FVector>();
    for (int i = 0; i < Count; i++)
    {
        const FVector& Center = Plan.Sites[i % Plan.Sites.size()].Center;
        FVector Spot;
        float cnx = 0.5f, cny = 0.5f;
        if (g_BotMapBounds.Valid && Nihon_GetBotCustomSpawn(i, cnx, cny))
        {
            FVector Probe = NormToWorld(cnx, cny, Center.Z + 600.f);
            Spot = FVector(Probe.X, Probe.Y, Center.Z);
            FindFloor(Probe, nullptr, nullptr, Spot);
        }
        else if (i < (int)Starts.size())
            Spot = Starts[i];
        else if (bAttack || (!FindSpot(Center, 1100.f, Spot) && !FindSpot(Center, 2500.f, Spot)))
        {
            RemoveBotPawn(Bots[i]);
            continue;
        }
        SpawnBot(Bots[i], i, Spot);
        float gnx = 0.5f, gny = 0.5f;
        if (g_BotMapBounds.Valid && Nihon_GetBotCustomGoal(i, gnx, gny) && Bots[i].Pawn)
        {
            FVector GProbe = NormToWorld(gnx, gny, Spot.Z + 600.f);
            FVector GFloor(GProbe.X, GProbe.Y, Spot.Z);
            FindFloor(GProbe, Bots[i].Pawn, nullptr, GFloor);
            Bots[i].Goal = GFloor;
        }
        float lnx = 0.5f, lny = 0.5f;
        WorldToNorm(Spot, lnx, lny);
        Nihon_UpdateBotLivePos(i, lnx, lny, true);
    }
    if (Sites.size() > 1)
    {
        std::vector<FVector> Path;
        const bool bNav = FindPath(Sites[0].Center, Sites[1].Center, nullptr, Path);
        AresLog("[Bot] carte de navigation: %s (%d points)", bNav ? "oui" : "non", (int)Path.size());
    }
}

static void StopFire(FBot& Bot)
{
    if (!Bot.bFiring)
        return;
    Bot.bFiring = false;
    UActorComponent* Component = Bot.Pawn ? Bot.Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass()) : nullptr;
    if (UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr)
        SendStop(Manager, &Bot.FireID);
}

// L'arme d'un bot mort tombe a ses pieds. L'originale est seulement cachee : elle est
// detruite avec lui, au debut de la manche suivante.
static void DropBotWeapon(FBot& Bot)
{
    AAresEquippable* Gun = Bot.StowedGun ? Bot.StowedGun : Bot.Pawn->Inventory ? Bot.Pawn->Inventory->CurrentEquippable : nullptr;
    Bot.StowedGun = nullptr;
    if (!Gun)
        return;
    const FVector At = Bot.Pawn->K2_GetActorLocation();
    const float Yaw = Bot.Pawn->K2_GetActorRotation().Yaw;
    AAresEquippable* Fresh = SpawnOnGround(Gun, FVector(At.X, At.Y, At.Z + 15.f), Yaw);
    if (!Fresh)
        return;
    Gun->SetActorHiddenInGame(true);
    Gun->ForceNetUpdate();
    ThrowItem(Fresh, nullptr, FVector(cosf(Yaw * 0.01745329f) * 180.f, sinf(Yaw * 0.01745329f) * 180.f, 120.f), Yaw);
    AresLog("[Sol] %s lache par un bot, skin=%s", Fresh->GetName().c_str(), NameOf(Fresh->SkinDataAsset).c_str());
}

static bool IsDagger(UObject* Weapon);
static bool bBurstThrow = false; // clic droit : tous les kunais d'un coup
static bool bHeavySwing = false; // couteau, clic droit
static void HitDoor(AShooterCharacter* Shooter, const FVector& Eye, const FVector& Dir, const FGunInfo* Gun, float Damage, float Range); // Extras.inl
static void PlayFinisher(FBot& Bot, UObject* Weapon);

static void HitBot(FBot& Bot, AShooterPlayerController* Killer, UObject* Weapon, float Damage, bool bHead, const FVector& At, const FVector& Dir)
{
    AShooterCharacter* Pawn = Bot.Pawn;
    AShooterCharacter* Attacker = Killer ? Killer->CachedShooterCharacter : nullptr;
    if (GetTickCount64() < Bot.VulnerableUntil)
        Damage *= 2.f;
    UDamageSectionComponent* Health = GetSection(Pawn, EDamageSectionType::Health);
    const float LifeBefore = Health ? Health->Life : 0.f;
    const bool bKilled = Hurt(Pawn, Damage, false);
    if (Killer && LifeBefore > 0.f)
    {
        const std::string Name = NameOf(Weapon);
        const bool bAbility = !Weapon || (Name.find("Ability_") == 0 && Name.find("Ability_Melee") != 0 && Name.find("X_Dagger") == std::string::npos);
        ReportDamage(Killer, Bot.AI->PlayerState, true, Damage, bAbility ? -1 : bHead ? 1 : At.Z < Pawn->K2_GetActorLocation().Z - 15.f ? 2 : 0, Weapon, bKilled);
    }
    if (Killer)
        {
        AddTally(Killer->PlayerState, bKilled, 0, (int)min(Damage, LifeBefore) + (bKilled ? 150 : 0));
        if (bKilled)
        {
            AddMoney(Killer, kKillReward, "elimination");
            AddUltimatePoint(Killer, "elimination");
            AddSignatureKill(Killer);
            OnReynaKill(Killer, Pawn);
            if (IsDagger(Weapon) && !bBurstThrow)
                OnDaggerKill(Killer);
        }
    }
    if (bKilled)
        AddTally(Bot.AI->PlayerState, 0, 1, 0);
    if (bKilled)
        StopFire(Bot);
    NotifyHit(Pawn, Killer, Attacker, Weapon, Damage, bHead, bKilled, At, Dir);
    if (!bKilled)
        return;

    Bot.bDead = true;
    AShooterPlayerState* State = Bot.AI->PlayerState->Cast<AShooterPlayerState>();
    State->SpawnedCharacterState.bIsAlive = false;
    State->ForceNetUpdate();
    const bool bNative = Pawn->DamageHandler && !Pawn->DamageHandler->bAlive;
    if (Pawn->DamageHandler)
        Pawn->DamageHandler->bAlive = false;

    // Choix de l'animation de mort par le jeu, si son code serveur existe encore.
    UShooterCharacterDeathReactionComponent* Reaction = Pawn->DeathReactionComponent;
    if (Reaction && Pawn->DamageHandler && Pawn->DamageHandler->KillingDamageResponse)
    {
        UAresHitReactions* List = Pawn->DeathReactionObject;
        UClass* Template = Pawn->DeathReactionTemplateAsset;
        if (!List && Template)
            List = (UAresHitReactions*)Template->DefaultObject;
        ForwardEffectsOf = Pawn;
        if (List)
            Reaction->AuthTriggerDeathReaction(Pawn, List, Pawn->DamageHandler->KillingDamageResponse);
        ForwardEffectsOf = nullptr;
        AresLog("[Bot] reaction de mort: liste=%s animation=%s", NameOf(List).c_str(), NameOf(Reaction->DeathAnimMontage).c_str());
    }
    Pawn->SetActorEnableCollision(false);
    Pawn->ForceNetUpdate();
    DropBotWeapon(Bot);

    if (Killer && Attacker)
    {
        const int Kills = ++RoundKills[Killer];
        AShooterPlayerState* KillerState = Killer->PlayerState ? Killer->PlayerState->Cast<AShooterPlayerState>() : nullptr;
        TArray<FAresAssist> Assists;
        GetGameState()->ClientReceivePlayerKillEvent(KillerState, State, Kills, 0, Weapon ? Weapon->Cast<AAresEquippable>() : nullptr, Assists);
        Attacker->MulticastNotifyKilledEnemy(Attacker, Pawn, Kills);
        AresLog("[Bot] kill numero %d annonce", Kills);
    }

    int Left = 0;
    for (FBot& Other : Bots)
        Left += Other.Pawn && !Other.bDead;
    AresLog("[Bot] %s elimine (%s), restants=%d", Pawn->GetName().c_str(), bNative ? "mort native" : "mort par le GS", Left);
    if (!Left && Killer && GetGameState()->Phase == EAresGamePhase::InRound)
        PlayFinisher(Bot, Weapon);
}
// --- Tirs du joueur -------------------------------------------------------------

void OnFiringState(UObject* Weapon, bool bFiring) // AresInventory.cpp
{
    if (bFiring)
        FiringWeapons[Weapon] = true;
    else
        FiringWeapons.erase(Weapon);
}

static bool IsDagger(UObject* Weapon) { return Weapon && Weapon->GetName().find("X_Dagger") != std::string::npos; }

static bool IsKnife(UObject* Weapon) { return Weapon && Weapon->GetName().find("Ability_Melee") == 0; }

static bool HitIce(AShooterCharacter* Shooter, const FVector& Eye, const FVector& Dir, const FGunInfo* Gun, float Plain, float Range); // Thorne.inl
static void ShotFired(UObject* Weapon)
{
    const bool bKnife = IsKnife(Weapon);
    const float KnifeRange = 180.f;
    AShooterPlayerController* Shooter = nullptr;
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC->CachedShooterCharacter->Inventory && (PC->CachedShooterCharacter->Inventory->CurrentEquippable == Weapon || (IsDagger(Weapon) && OwnsItem(PC->CachedShooterCharacter, Weapon))))
            Shooter = PC;
    if (!Shooter || IsPlayerDead(Shooter))
        return;

    AShooterCharacter* Character = Shooter->CachedShooterCharacter;
    const FRotator View = Shooter->GetControlRotation();
    const float Pitch = View.Pitch * 0.01745329f, Yaw = View.Yaw * 0.01745329f;
    const FVector Dir(cosf(Pitch) * cosf(Yaw), cosf(Pitch) * sinf(Yaw), sinf(Pitch));
    const FVector Body = Character->K2_GetActorLocation();
    const FVector Eye(Body.X, Body.Y, Body.Z + (Character->BaseEyeHeight > 20.f ? Character->BaseEyeHeight : 64.f));
    const float Flat = Dir.X * Dir.X + Dir.Y * Dir.Y;

    FBot* Best = nullptr;
    float BestTime = 1e9f;
    bool bHead = false;
    FVector HitAt;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead || Flat < 0.0001f)
            continue;
        const FVector At = Bot.Pawn->K2_GetActorLocation();
        const float Time = ((At.X - Eye.X) * Dir.X + (At.Y - Eye.Y) * Dir.Y) / Flat;
        if (Time <= 0.f || Time >= BestTime)
            continue;
        if (bKnife && Time > KnifeRange)
            continue;
        const FVector Hit(Eye.X + Dir.X * Time, Eye.Y + Dir.Y * Time, Eye.Z + Dir.Z * Time);
        const float Side = Distance2D(Hit, At), Height = Hit.Z - (At.Z - Bot.HalfHeight), Top = Bot.HalfHeight * 2.f;
        if (Side > 42.f || Height < -5.f || Height > Top + 8.f || !IsClear(Eye, Hit, Character, Bot.Pawn))
            continue;
        Best = &Bot;
        BestTime = Time;
        bHead = !bKnife && Height > Top - 34.f && Side < 24.f;
        HitAt = Hit;
    }

    // Un tir s'entend : les bots proches se retournent.
    for (FBot& Bot : Bots)
        if (!bKnife && Bot.Pawn && !Bot.bDead && !Bot.Target && Distance2D(Bot.Pawn->K2_GetActorLocation(), Body) < 2500.f)
        {
            Bot.LastSeen = Body;
            Bot.AlertUntil = GetTickCount64() + 6000;
            if (!Bot.bSearching && Random(0.f, 1.f) < 0.5f) // l'autre moitie tient sa position
            {
                Bot.bSearching = true;
                Bot.NextGoal = min(Bot.NextGoal, GetTickCount64() + (uint64)Random(300.f, 1500.f));
            }
        }
    const FGunInfo* Gun = FindGun(Weapon->GetName()); // sinon ultime ou couteau
    const float Plain = bKnife && bHeavySwing ? 75.f : 50.f;
    if (!Best)
    {
        if (!HitIce(Character, Eye, Dir, Gun, Plain, bKnife ? KnifeRange : 10000.f))
            HitDoor(Character, Eye, Dir, Gun, Plain, bKnife ? KnifeRange : 10000.f);
        return;
    }
    const float Damage = Gun ? floorf(GunDamage(*Gun, Distance2D(Eye, HitAt)) * (bHead ? Gun->Head : 1.f)) : Plain * (bHead ? 3.f : 1.f);
    Best->LastSeen = Body; // touche : il se retourne
    Best->AlertUntil = GetTickCount64() + 6000;
    if (!Best->Target)
    {
        Best->bSearching = true;
        Best->NextGoal = GetTickCount64() + 700;
    }
    if (bHead)
        AresLog("[Degats] tir a la tete");
    HitBot(*Best, Shooter, Weapon, GetTickCount64() < Best->FragileUntil ? Damage * 2.f : Damage, bHead, HitAt, Dir);
}

static std::vector<UObject*> PendingShots; // traites dans TickBots, sous protection

static bool ShotsCount() // la manche decidee (explosion, desamorcage), on peut encore tirer
{
    AShooterGameState* GameState = GetGameState();
    return !bBotsBroken && GameState && (GameState->Phase == EAresGamePhase::InRound || GameState->Phase == EAresGamePhase::RoundEnding);
}

void OnAmmoChanged(UObject* Weapon, int32 Before, int32 After) // AresInventory.cpp
{
    if (bBotsBroken || After >= Before || Before - After > 3 || FiringWeapons.find(Weapon) == FiringWeapons.end())
        return;
    if (ShotsCount())
        PendingShots.push_back(Weapon);
}

void OnThrowState(UObject* Weapon, bool bBurst) // AresInventory.cpp
{
    if (!IsDagger(Weapon))
        return;
    const bool bCounts = ShotsCount();
    AresLog("[Ultime] kunai lance (%s)%s", bBurst ? "clic droit" : "clic gauche", bCounts ? "" : ", hors manche");
    bBurstThrow = bBurst;
    if (bCounts)
        PendingShots.push_back(Weapon);
}

void OnSwingState(UObject* Weapon, bool bHeavy) // AresInventory.cpp
{
    AShooterGameState* GameState = GetGameState();
    if (!IsKnife(Weapon) || bBotsBroken || !GameState)
        return;
    bHeavySwing = bHeavy;
    PendingShots.push_back(Weapon);
}

// --- Tirs des bots ----------------------------------------------------------------
// Chez le client, l'effet de tir d'un autre joueur simule lui-meme les balles (traces,
// flamme, son, animation) tant qu'il dure, a condition de connaitre l'etat de tir de l'arme.
// Effet de tir d'un personnage (bot ou tourelle), jusqu'a SendStop.
static bool SendFire(AShooterCharacter* Pawn, UClass* Effect, FEffectID* ID)
{
    UActorComponent* Component = Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass());
    UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr;
    AAresEquippable* Weapon = Pawn->Inventory ? Pawn->Inventory->CurrentEquippable : nullptr;
    if (!Effect || !Manager || !Weapon)
        return false;

    UFiringStateComponent* State = nullptr;
    for (UFiringStateComponent* Candidate : GetObjectsOfClass<UFiringStateComponent>())
        if (Candidate->Outer == Weapon && (!State || Candidate->GetName() == "FiringState"))
            State = Candidate;
    static std::unordered_map<UClass*, bool> Logged;
    if (!Logged[Weapon->Class])
    {
        Logged[Weapon->Class] = true;
        AresLog("[Bot] tir de %s: effet=%s etat=%s", Weapon->GetName().c_str(), NameOf(Effect).c_str(), NameOf(State).c_str());
    }
    if (!State)
        return false;

    alignas(16) uint8 Data[0x48] = {};
    *(int32*)Data = -1; // pas d'acteur a attendre
    ((void (*)(void*, UObject*))(ImageBase + 0x18E4D30))(Data, State);        // contexte = etat de tir
    ((void (*)(UObject*, void*))((*(void***)State)[0x4C0 / 8]))(State, Data); // balles restantes
    static const uint8 Socket[0x10] = {};
    const FVector Zero(0.f, 0.f, 0.f);
    const FRotator None(0.f, 0.f, 0.f);
    FEffectID* Next = ((FEffectID * (*)())(ImageBase + 0x18F58B0))();
    if (++Next->EffectID <= 1)
        Next->EffectID = 2;
    *ID = *Next;
    ID->bLocalEffect = ID->bTransient = false;
    SentEffects.push_back(ID->EffectID);
    SendEffect(Manager, nullptr, Effect, Data, &Zero, &None, Socket, ID, -1.f, 3);
    for (int Offset : { 0x08, 0x28 }) // listes de nombres et d'objets remplies ci-dessus
        if (void* Memory = *(void**)(Data + Offset))
            ((void (*)(void*))(ImageBase + 0x21BF010))(Memory);
    return true;
}

static UClass* GunFireEffect(const FGunInfo& Gun)
{
    std::wstring Path = L"/Game/Equippables/Guns/";
    Path += Gun.Effect;
    const std::wstring Name = Path.substr(Path.find_last_of(L'/') + 1);
    UClass* Effect = FindObject<UClass>(Path + L"." + Name + L"_C");
    return Effect ? Effect : FindObject<UClass>(L"/Game/Equippables/Guns/Rifles/AK/FXC_AK_Fire.FXC_AK_Fire_C");
}

// Tirs des joueurs : chacun joue les siens, le serveur les envoie aux autres comme ceux des bots.
struct FPlayerFire
{
    AShooterCharacter* Pawn = nullptr;
    uint64 StopAt = 0;
    FEffectID ID{};
};
static std::unordered_map<AShooterPlayerController*, FPlayerFire> PlayerFires;

static void ShowPlayerFire(UObject* Weapon)
{
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    const FGunInfo* Gun = Players.size() > 1 ? FindGun(Weapon->GetName()) : nullptr;
    if (!Gun)
        return;
    for (AShooterPlayerController* PC : Players)
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        if (!Character->Inventory || Character->Inventory->CurrentEquippable != Weapon || IsPlayerDead(PC))
            continue;
        const uint64 StopAt = GetTickCount64() + (Gun->Interval < 200 ? Gun->Interval + 60 : 130);
        auto It = PlayerFires.find(PC);
        if (It != PlayerFires.end())
        {
            It->second.StopAt = StopAt;
            return;
        }
        FPlayerFire Fire;
        Fire.Pawn = Character;
        Fire.StopAt = StopAt;
        if (SendFire(Character, GunFireEffect(*Gun), &Fire.ID))
            PlayerFires[PC] = Fire;
        return;
    }
}

static void TickPlayerFires(const std::vector<AShooterPlayerController*>& Players)
{
    for (auto It = PlayerFires.begin(); It != PlayerFires.end();)
    {
        const bool bHere = std::find(Players.begin(), Players.end(), It->first) != Players.end() && It->first->CachedShooterCharacter == It->second.Pawn;
        if (bHere && GetTickCount64() < It->second.StopAt)
        {
            ++It;
            continue;
        }
        if (bHere)
        {
            UActorComponent* Component = It->second.Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass());
            if (UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr)
                SendStop(Manager, &It->second.ID);
        }
        It = PlayerFires.erase(It);
    }
}

// Client : seul ce que le serveur envoie porte un identifiant "non local".
bool IsOwnGunfire(UObject* Manager, UFunction* Function, const void* Params) // Launch.cpp
{
    static UFunction* Continuous = nullptr;
    if (!Continuous && Function->GetName() == "ClientPlayContinuousEffect")
        Continuous = Function;
    UClass* Effect = Function == Continuous && Params ? *(UClass**)Params : nullptr;
    if (!Effect || ((const FEffectID*)((const uint8*)Params + 0x90))->bLocalEffect)
        return false;
    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    if (!Local || !Local->Pawn || !Manager || Manager->Outer != Local->Pawn)
        return false;
    const std::string Path = Effect->Outer ? Effect->Outer->Name.GetRawString() : "";
    return Path.find("/Game/Equippables/Guns/") == 0 && Path.find("_Fire") != std::string::npos;
}

static void StartFire(FBot& Bot)
{
    const FGunInfo& Gun = *Bot.Gun;
    Bot.FireStopAt = GetTickCount64() + (Gun.Interval < 200 ? Gun.Interval + 60 : 130); // repousse a chaque balle
    if (Bot.bFiring)
        return;
    Bot.bFiring = SendFire(Bot.Pawn, GunFireEffect(Gun), &Bot.FireID);
}

// Un joueur mort laisse tomber son arme principale (sinon son pistolet) et le spike.
static void DropOnDeath(AShooterPlayerController* PC)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (!Character || !Character->Inventory)
        return;
    auto Get = [&](EAresItemSlot Index) -> AAresEquippable* {
        UItemSlot* Slot = Character->Inventory->ItemSlots[(uint8)Index];
        return Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
    };
    AAresEquippable* Gun = Get(EAresItemSlot::Primary);
    if (!Gun)
        Gun = Get(EAresItemSlot::Secondary);
    AAresEquippable* Spike = Get(EAresItemSlot::Level);
    const bool bGun = Gun && DropItem(PC, Gun, true, true);
    const bool bSpike = Spike && IsSpike(Spike) && DropItem(PC, Spike, true, true);
    AresLog("[Sol] mort de %s: arme lachee=%d, spike lache=%d", Character->GetName().c_str(), (int)bGun, (int)bSpike);
}

static void KillPlayer(AShooterPlayerController* PC, const char* By, FBot* Bot = nullptr, bool bHead = false, float Damage = 150.f)
{
    if (IsPlayerDead(PC))
        return;
    DeadPlayers[PC] = true;
    DropOnDeath(PC);
    if (AShooterCharacter* Victim = PC->CachedShooterCharacter)
    {
        const FVector At = Victim->K2_GetActorLocation();
        FVector Dir(0.f, 0.f, 1.f);
        if (Bot)
        {
            const FVector From = Bot->Pawn->K2_GetActorLocation();
            const float Length = max(1.f, Distance2D(From, At));
            Dir = FVector((At.X - From.X) / Length, (At.Y - From.Y) / Length, 0.f);
        }
        NotifyHit(Victim, Bot ? Bot->AI : nullptr, Bot ? Bot->Pawn : nullptr, Bot && Bot->Pawn->Inventory ? Bot->Pawn->Inventory->CurrentEquippable : nullptr, Damage, bHead, true, At, Dir, true);
    }
    AddTally(PC->PlayerState, 0, 1, 0);
    AddUltimatePoint(PC, "mort");
    ReportDeath(PC);
    if (AShooterPlayerState* PS = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr)
    {
        PS->SpawnedCharacterState.bIsAlive = false;
        PS->ForceNetUpdate();
    }
    AresLog("[Nihon][Combat] Player eliminated by %s", By);
}

static void BotShoots(FBot& Bot, const FVector& Eye, bool bMoving)
{
    const FGunInfo& Gun = *Bot.Gun;
    AShooterPlayerController* PC = Bot.Target;
    AShooterCharacter* Victim = PC->CachedShooterCharacter;
    const FVector At = Victim->K2_GetActorLocation();
    const float Distance = Distance2D(Eye, At);
    const FVector Speed = Victim->CharacterMovement ? Victim->CharacterMovement->Velocity : FVector(0.f, 0.f, 0.f);
    const bool bAuto = Gun.Interval < 200;

    // Fair, human-like bot accuracy and low headshot rate
    float Chance = (bAuto ? 0.14f : 0.22f) * max(0.08f, 1.f - Distance / (Gun.Range * 1.8f));
    if (Speed.X * Speed.X + Speed.Y * Speed.Y > 300.f * 300.f)
        Chance *= 0.60f;
    if (fabsf(Speed.Z) > 150.f)
        Chance *= 0.55f;
    if (bMoving)
        Chance *= Gun.Range > 2500.f ? 0.35f : 0.65f;
    if (bAuto)
        Chance *= max(0.45f, 1.f - 0.12f * Bot.Burst);
    Chance = max(0.03f, Chance);
    if (GetTickCount64() < Bot.DazedUntil)
        Chance *= 0.25f;
    StartFire(Bot);
    if (Random(0.f, 1.f) >= Chance)
        return;
    const bool bHead = Random(0.f, 1.f) < 0.02f;
    const float Damage = floorf(GunDamage(Gun, Distance) * (bHead ? Gun.Head : 1.f));
    const float Length = max(1.f, Distance);
    if (IsShade(Victim) || IsUntouchable(Victim)) // ni degats ni impact affiche
    {
        Hurt(Victim, Damage, true);
        return;
    }
    const bool bKilled = Hurt(Victim, Damage, true);
    if (!bKilled) // sinon KillPlayer envoie le coup mortel
        NotifyHit(Victim, Bot.AI, Bot.Pawn, Bot.Pawn->Inventory ? Bot.Pawn->Inventory->CurrentEquippable : nullptr, Damage, bHead, false, At, FVector((At.X - Eye.X) / Length, (At.Y - Eye.Y) / Length, 0.f));
    AddTally(Bot.AI->PlayerState, bKilled, 0, (int)min(Damage, 150.f) + (bKilled ? 150 : 0));
    ReportDamage(PC, Bot.AI->PlayerState, false, Damage, bHead ? 1 : 0, Bot.Pawn->Inventory ? Bot.Pawn->Inventory->CurrentEquippable : nullptr, bKilled);
    if (bKilled)
    {
        AddBotMoney(Bot.Index, kKillReward);
        KillPlayer(PC, Bot.Pawn->GetName().c_str(), &Bot, bHead, Damage);
        Bot.Target = nullptr;
    }
}

// --- Ce que voient et entendent les bots ----------------------------------------------
static bool IsBehindWall(const FVector& From, const FVector& To); // Abilities.inl
static bool ViperBlocks(const FVector& From, const FVector& To); // Viper.inl
static float SargeSmokeRadius(AActor* Smoke); // Sarge.inl
static bool IsBehindSmoke(const FVector& From, const FVector& To)
{
    if (IsBehindWall(From, To) || ViperBlocks(From, To))
        return true;
    static std::vector<AActor*> Smokes;
    static uint64 Next = 0;
    if (GetTickCount64() >= Next)
    {
        Next = GetTickCount64() + 300;
        Smokes.clear();
        static std::unordered_map<UClass*, bool> IsSmoke;
        for (AActor* Actor : GetObjectsOfClass<AActor>())
        {
            auto It = IsSmoke.find(Actor->Class);
            if (It == IsSmoke.end())
            {
                const std::string Name = Actor->Class->GetName();
                It = IsSmoke.emplace(Actor->Class, Name == "Zone_Gumshoe_4_Cage_C" || (Name.find("_Pandemic_") == std::string::npos && (Name.find("GameObject") == 0 || Name.find("Zone_") == 0) && Name.find("Smoke") != std::string::npos && Name.find("SmokeManager") == std::string::npos)).first; // Viper : ViperBlocks
                if (It->second)
                    AresLog("[Bot] fumee reconnue: %s", Name.c_str());
            }
            if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
                Smokes.push_back(Actor);
        }
    }
    const FVector Line(To.X - From.X, To.Y - From.Y, To.Z - From.Z);
    const float Square = max(1.f, Line.X * Line.X + Line.Y * Line.Y + Line.Z * Line.Z);
    for (AActor* Smoke : Smokes)
    {
        const FVector At = Smoke->K2_GetActorLocation();
        const float Part = max(0.f, min(1.f, ((At.X - From.X) * Line.X + (At.Y - From.Y) * Line.Y + (At.Z - From.Z) * Line.Z) / Square));
        const float X = From.X + Line.X * Part - At.X, Y = From.Y + Line.Y * Part - At.Y, Z = From.Z + Line.Z * Part - At.Z;
        const std::string Kind = Smoke->Class->GetName();
        const bool bCage = Kind.find("Zone_Gumshoe") == 0; // creuse : on se voit a l'interieur
        const float Radius = Kind.find("Zone_Wraith") == 0 ? 400.f : bCage ? 372.f : Kind.find("GameObject_Sarge") == 0 ? SargeSmokeRadius(Smoke) : 300.f;
        if (bCage && Distance2D(From, At) < Radius && Distance2D(To, At) < Radius)
            continue;
        if (X * X + Y * Y + Z * Z < Radius * Radius)
            return true;
    }
    return false;
}

static bool CanSee(FBot& Bot, const FVector& Eye, AShooterPlayerController* PC)
{
    if (GetTickCount64() < Bot.BlindUntil)
        return false;
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector At = Character->K2_GetActorLocation();
    const float Distance = Distance2D(Eye, At);
    if (Distance > (GetTickCount64() < Bot.NearsightUntil ? 600.f : 6000.f) || IsVanished(Character))
        return false;
    const float Yaw = Bot.Yaw * 0.01745329f;
    const float Front = Distance > 1.f ? ((At.X - Eye.X) * cosf(Yaw) + (At.Y - Eye.Y) * sinf(Yaw)) / Distance : 1.f;
    if (Bot.Target != PC && Front < 0.45f && Distance > 250.f) // hors du champ de vision
        return false;
    if (!IsClear(Eye, FVector(At.X, At.Y, At.Z + 60.f), Bot.Pawn, Character) && !IsClear(Eye, At, Bot.Pawn, Character))
        return false;
    return Distance < 300.f || !IsBehindSmoke(Eye, FVector(At.X, At.Y, At.Z + 30.f));
}

// Un bot previent les autres : les plus proches viennent, chacun par son cote.
static void CallOut(FBot& Caller, const FVector& Where)
{
    const uint64 Now = GetTickCount64();
    static uint64 NextCall = 0;
    if (Now < NextCall)
        return;
    NextCall = Now + 2500;
    for (FBot& Other : Bots)
    {
        if (&Other == &Caller || !Other.Pawn || Other.bDead || Other.Target || Other.bSearching)
            continue;
        const float Distance = Distance2D(Other.Pawn->K2_GetActorLocation(), Where);
        if (bBombPlanted || (Distance > 3500.f && Random(0.f, 1.f) < 0.6f)) // quelqu'un doit garder l'autre site
            continue;
        Other.LastSeen = Where;
        Other.bSearching = true;
        Other.bFlank = true;
        Other.AlertUntil = Now + 8000;
        Other.NextGoal = Now + (uint64)Random(400.f, 1200.f); // le temps de comprendre l'appel
    }
}

// --- Deplacements ---------------------------------------------------------------------
static void GoTo(FBot& Bot, const FVector& From, const FVector& To)
{
    Bot.Goal = To;
    Bot.Step = 0;
    if (!FindPath(From, To, Bot.Pawn, Bot.Path))
        Bot.Path = { To };
}

static float YawTo(const FVector& From, const FVector& To) { return atan2f(To.Y - From.Y, To.X - From.X) * 57.29578f; }

// Direction d'ou viendra l'ennemi : le debut du chemin vers son depart.
static float WatchYaw(FBot& Bot, const FVector& From)
{
    for (auto& Pair : SpawnPoints)
    {
        std::vector<FVector> Path;
        const FVector& Enemy = Pair.second.Location;
        if (!FindPath(From, FVector(Enemy.X, Enemy.Y, Enemy.Z - 88.f), Bot.Pawn, Path))
            return YawTo(From, Enemy);
        for (const FVector& Point : Path)
            if (Distance2D(Point, From) > 350.f)
                return YawTo(From, Point);
        return YawTo(From, Enemy);
    }
    return Bot.Yaw;
}

// Place proche que l'ennemi ne voit pas.
static bool FindCover(const FVector& Feet, const FVector& Enemy, FVector& Out)
{
    for (int Try = 0; Try < 5; Try++)
    {
        FVector Spot;
        if (FindSpot(Feet, 800.f, Spot) && !IsClear(FVector(Spot.X, Spot.Y, Spot.Z + 120.f), FVector(Enemy.X, Enemy.Y, Enemy.Z + 60.f), nullptr, nullptr))
        {
            Out = Spot;
            return true;
        }
    }
    return false;
}

static int NearestBot(const FVector& Where)
{
    int Best = -1;
    float BestDistance = 1e9f;
    for (size_t i = 0; i < Bots.size(); i++)
    {
        if (!Bots[i].Pawn || Bots[i].bDead)
            continue;
        const float Distance = Distance2D(Bots[i].Pawn->K2_GetActorLocation(), Where);
        if (Distance < BestDistance)
        {
            BestDistance = Distance;
            Best = (int)i;
        }
    }
    return Best;
}

static void ChooseGoal(FBot& Bot, const FVector& Feet)
{
    const uint64 Now = GetTickCount64();
    const bool bAttack = BotRole() == EAresTeamRole::Attacker;
    AActor* Bomb = bBombPlanted ? FindPlantedBomb() : nullptr;
    Bot.NextGoal = Now + (uint64)Random(3000.f, 6000.f);
    Bot.HoldYaw = 1000.f; // recalcule a l'arrivee
    FVector Spot;

    if (Bomb && !bAttack) // reprise du site : le plus proche desamorce, les autres couvrent
    {
        const FVector At = Bomb->K2_GetActorLocation();
        if (NearestBot(At) == Bot.Index)
            GoTo(Bot, Feet, At);
        else if (FindSpot(At, 700.f, Spot))
            GoTo(Bot, Feet, Spot);
        return;
    }
    if (Bot.bSearching) // dernier endroit ou le joueur a ete vu ou entendu
    {
        Bot.bSearching = false;
        const bool bFlank = Bot.bFlank;
        Bot.bFlank = false;
        GoTo(Bot, Feet, bFlank && FindSpot(Bot.LastSeen, 900.f, Spot) ? Spot : Bot.LastSeen);
        return;
    }
    if (Bomb) // attaque : on garde le spike
    {
        const FVector At = Bomb->K2_GetActorLocation();
        Bot.NextGoal = Now + (uint64)Random(6000.f, 11000.f);
        if (FindSpot(At, 1000.f, Spot))
            GoTo(Bot, Feet, Spot);
        return;
    }
    if (Plan.Sites.empty())
    {
        if (FindSpot(Feet, 700.f, Spot))
            GoTo(Bot, Feet, Spot);
        return;
    }
    if (bAttack)
    {
        const FVector Site = Plan.Sites[Plan.Target % Plan.Sites.size()].Center;
        if (GroundSpike && NearestBot(GroundSpike->K2_GetActorLocation()) == Bot.Index)
        {
            GoTo(Bot, Feet, GroundSpike->K2_GetActorLocation());
            return;
        }
        const bool bCarrier = Carrier == Bot.Index;
        if (bCarrier || Distance2D(Feet, Site) > 1000.f)
            Bot.NextGoal = Now + 15000; // le chemin est long
        if (FindSpot(Site, bCarrier ? 220.f : 900.f, Spot))
            GoTo(Bot, Feet, Spot);
        return;
    }
    // Defense : chacun son site ; on tient un angle, puis on en change.
    const FVector Home = Plan.Sites[Bot.Index % Plan.Sites.size()].Center;
    Bot.NextGoal = Now + (uint64)Random(7000.f, 15000.f);
    if (FindSpot(Home, 1200.f, Spot))
        GoTo(Bot, Feet, Spot);
}

static float TurnTo(float From, float To, float Limit)
{
    float Delta = fmodf(To - From, 360.f);
    if (Delta > 180.f)
        Delta -= 360.f;
    if (Delta < -180.f)
        Delta += 360.f;
    return From + max(-Limit, min(Limit, Delta));
}

// Avance dans une direction si rien ne gene. Rend faux contre un mur ou au bord du vide.
static bool StepBot(FBot& Bot, FVector& Feet, float X, float Y, float Speed, float Length, FVector& Velocity)
{
    if (GetTickCount64() < Bot.SlowedUntil || GetTickCount64() < Bot.DazedUntil)
    {
        Speed *= 0.5f;
        Length *= 0.5f;
    }
    const FVector Knee(Feet.X, Feet.Y, Feet.Z + 60.f);
    if (IsIced(Knee, FVector(Knee.X + X * 55.f, Knee.Y + Y * 55.f, Knee.Z), Bot.Pawn, nullptr))
        Bot.IceUntil = GetTickCount64() + 1500;
    const FVector Ahead(Feet.X + X * Length, Feet.Y + Y * Length, Feet.Z);
    FVector Floor;
    if (!IsClear(Knee, FVector(Knee.X + X * 55.f, Knee.Y + Y * 55.f, Knee.Z), Bot.Pawn, nullptr)
        || !FindFloor(FVector(Ahead.X, Ahead.Y, Feet.Z - 45.f), Bot.Pawn, nullptr, Floor) || Floor.Z < Feet.Z - 120.f)
        return false;
    Feet = FVector(Ahead.X, Ahead.Y, Floor.Z);
    Velocity = FVector(X * Speed, Y * Speed, 0.f);
    return true;
}

static void MoveBot(FBot& Bot, FVector& Feet, float DeltaTime, FVector& Velocity)
{
    while (Bot.Step < Bot.Path.size() && Distance2D(Bot.Path[Bot.Step], Feet) < 45.f)
        ++Bot.Step;
    if (Bot.Step >= Bot.Path.size())
        return;
    const FVector& Next = Bot.Path[Bot.Step];
    const float Distance = Distance2D(Next, Feet);
    const float X = (Next.X - Feet.X) / Distance, Y = (Next.Y - Feet.Y) / Distance;
    // Court en rotation, marche quand l'ennemi est annonce tout pres.
    const bool bCareful = !Bot.Target && GetTickCount64() < Bot.AlertUntil && Distance2D(Feet, Bot.LastSeen) < 1300.f;
    const float Speed = bCareful ? 160.f : 265.f;
    if (!StepBot(Bot, Feet, X, Y, Speed, min(Distance, Speed * DeltaTime), Velocity))
    {
        Bot.Path.clear(); // mur, vide ou obstacle : autre but
        Bot.Step = 0;
        Bot.NextGoal = min(Bot.NextGoal, GetTickCount64() + 400);
        return;
    }
    if (!Bot.Target) // regarde ou il va, ou deja vers l'ennemi annonce
        Bot.Yaw = TurnTo(Bot.Yaw, bCareful ? YawTo(Feet, Bot.LastSeen) : atan2f(Y, X) * 57.29578f, 360.f * DeltaTime);
}

static void Reload(FBot& Bot)
{
    if (Bot.ReloadUntil)
        return;
    Bot.ReloadUntil = GetTickCount64() + Bot.Gun->Reload;
    StopFire(Bot);
}

static void TakeCover(FBot& Bot, const FVector& Feet, uint64 Time)
{
    FVector Spot;
    if (GetTickCount64() < Bot.CoverUntil || !FindCover(Feet, Bot.LastSeen, Spot))
        return;
    GoTo(Bot, Feet, Spot);
    Bot.CoverUntil = GetTickCount64() + Time;
    Bot.NextGoal = Bot.CoverUntil;
}

// Combat : viser, tirer par rafales, se decaler entre deux, se cacher pour recharger.
static void Fight(FBot& Bot, FVector& Feet, const FVector& Eye, float DeltaTime, FVector& Velocity, float& Pitch)
{
    const uint64 Now = GetTickCount64();
    const FGunInfo& Gun = *Bot.Gun;
    const FVector At = Bot.Target->CachedShooterCharacter->K2_GetActorLocation();
    const float Distance = Distance2D(At, Eye), Wanted = YawTo(Eye, At);
    Bot.LastSeen = At;
    Bot.AlertUntil = Now + 8000;
    Bot.Yaw = TurnTo(Bot.Yaw, Wanted, 240.f * DeltaTime);
    Pitch = atan2f(At.Z + 20.f - Eye.Z, max(1.f, Distance)) * 57.29578f;

    UDamageSectionComponent* Health = GetSection(Bot.Pawn, EDamageSectionType::Health);
    if (Bot.Ammo <= 0)
        Reload(Bot);
    if (Bot.ReloadUntil)
        TakeCover(Bot, Feet, 2500);
    else if (!Bot.bRetreated && Health && Health->Life < 40.f)
    {
        Bot.bRetreated = true;
        if (Random(0.f, 1.f) < 0.65f)
            TakeCover(Bot, Feet, 2000);
    }

    if (Now < Bot.CoverUntil)
        MoveBot(Bot, Feet, DeltaTime, Velocity);
    else if (Gun.Range < 1200.f && Distance > Gun.Range) // fusil a pompe : il faut s'approcher
    {
        StepBot(Bot, Feet, (At.X - Feet.X) / Distance, (At.Y - Feet.Y) / Distance, 265.f, 265.f * DeltaTime, Velocity);
    }
    else if (Now < Bot.StrafeUntil)
    {
        const float Side = (Wanted + 90.f * Bot.StrafeSide) * 0.01745329f;
        if (!StepBot(Bot, Feet, cosf(Side), sinf(Side), 155.f, 155.f * DeltaTime, Velocity))
            Bot.StrafeSide = -Bot.StrafeSide;
    }

    const float Off = fabsf(TurnTo(0.f, Wanted - Bot.Yaw, 180.f));
    if (Now < Bot.NextShot || Bot.ReloadUntil || Off > 10.f)
        return;
    BotShoots(Bot, Eye, Velocity.X != 0.f || Velocity.Y != 0.f);
    --Bot.Ammo;
    const int Burst = Distance > 3500.f ? max(1, Gun.Burst / 2) : Gun.Burst; // plus court de loin
    if (++Bot.Burst < Burst)
        Bot.NextShot = Now + Gun.Interval;
    else
    {
        Bot.Burst = 0;
        const uint64 Pause = (uint64)Random(520.f, 950.f);
        Bot.NextShot = Now + max((uint64)Gun.Interval, Pause);
        Bot.StrafeUntil = Now + Pause;
        Bot.StrafeSide = Random(0.f, 1.f) < 0.5f ? -1.f : 1.f;
    }
}

static void LookAround(FBot& Bot, const FVector& Eye)
{
    const uint64 Now = GetTickCount64();
    AShooterPlayerController* Seen = nullptr;
    float Nearest = 1e9f;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (IsPlayerDead(PC))
            continue;
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        const FVector At = Character->K2_GetActorLocation();
        const float Distance = Distance2D(At, Eye);
        if (CanSee(Bot, Eye, PC))
        {
            if (Distance < Nearest)
            {
                Nearest = Distance;
                Seen = PC;
            }
            continue;
        }
        // Pas entendus : le joueur court pres du bot.
        const FVector Speed = Character->CharacterMovement ? Character->CharacterMovement->Velocity : FVector(0.f, 0.f, 0.f);
        if (!Bot.Target && Distance < 1500.f && fabsf(At.Z - Eye.Z) < 400.f && Speed.X * Speed.X + Speed.Y * Speed.Y > 420.f * 420.f)
        {
            Bot.LastSeen = At;
            Bot.AlertUntil = Now + 5000;
        }
    }
    if (Seen && Seen != Bot.Target)
    {
        // Plus rapide s'il s'y attendait (allie qui previent, bruit de pas, tir).
        const bool bReady = Now < Bot.AlertUntil;
        Bot.NextShot = Now + (uint64)(bReady ? Random(380.f, 650.f) : Random(580.f, 950.f));
        Bot.Burst = 0;
        CallOut(Bot, Seen->CachedShooterCharacter->K2_GetActorLocation());
    }
    if (!Seen && Bot.Target)
    {
        Bot.bSearching = true;
        Bot.NextGoal = max(Bot.CoverUntil, Now + (uint64)Random(400.f, 1500.f)); // attend un peu, vise l'angle
    }
    Bot.Target = Seen;
}

static bool IsBusy(FBot& Bot); // pose ou desamorcage en cours
static bool IsDefusing(FBot& Bot);
static void TickUseEffect(); // Extras.inl

static void FlashFrom(const FVector& At, AActor* Projectile, float Seconds); // Abilities.inl

static void TickBotAbility(FBot& Bot, FVector& Feet, const FVector& Eye, uint64 Now)
{
    if (Bot.AbilityUses >= 2)
        return;
    if (!Bot.NextAbility)
    {
        Bot.NextAbility = Now + (uint64)Random(5000.f, 11000.f);
        return;
    }
    if (Now < Bot.NextAbility)
        return;

    const char* CodePtr = Nihon_GetBotAgentCode(Bot.Index);
    const std::string Code = CodePtr ? CodePtr : "Wushu";
    UDamageSectionComponent* Health = GetSection(Bot.Pawn, EDamageSectionType::Health);

    // Sage: self-heal when injured
    if (Code == "Thorne")
    {
        if (Health && Health->Life > 1.f && Health->Life < 75.f)
        {
            const float NewLife = min(Health->MaximumLife, Health->Life + 45.f);
            SetLife(Health, NewLife);
            Bot.Pawn->ForceNetUpdate();
            ++Bot.AbilityUses;
            Bot.NextAbility = Now + 18000;
            AresLog("[Bot] %d (Sage) used Healing Orb -> %.0f HP", Bot.Index, NewLife);
        }
        return;
    }

    // Jett: tactical sideways dash when low HP in combat
    if (Code == "Wushu")
    {
        if (Bot.Target && Health && Health->Life < 70.f)
        {
            const float SideRad = (Bot.Yaw + 90.f * Bot.StrafeSide) * 0.01745329f;
            FVector DashVel{};
            for (int step = 0; step < 5; ++step)
            {
                if (!StepBot(Bot, Feet, cosf(SideRad), sinf(SideRad), 900.f, 65.f, DashVel))
                    break;
            }
            ++Bot.AbilityUses;
            Bot.NextAbility = Now + 16000;
            AresLog("[Bot] %d (Jett) used Tailwind dash", Bot.Index);
        }
        return;
    }

    // Phoenix / Reyna / Breach: flash when engaging a visible player
    if (Code == "Phoenix" || Code == "Vampire" || Code == "Breach")
    {
        if (Bot.Target && Bot.Target->CachedShooterCharacter)
        {
            const FVector TargetLoc = Bot.Target->CachedShooterCharacter->K2_GetActorLocation();
            const float Dist = Distance2D(Eye, TargetLoc);
            if (Dist > 350.f && Dist < 2400.f)
            {
                const float dx = (TargetLoc.X - Eye.X) / max(1.f, Dist);
                const float dy = (TargetLoc.Y - Eye.Y) / max(1.f, Dist);
                const FVector FlashPos(Eye.X + dx * 220.f, Eye.Y + dy * 220.f, Eye.Z + 10.f);
                FlashFrom(FlashPos, Bot.Pawn, 1.25f);
                ++Bot.AbilityUses;
                Bot.NextAbility = Now + 18000;
                AresLog("[Bot] %d (%s) used Flash", Bot.Index, Code.c_str());
            }
        }
        return;
    }

    // Omen / Brimstone / Viper / Cypher: deploy smoke toward last known player position
    if (Code == "Wraith" || Code == "Sarge" || Code == "Pandemic" || Code == "Gumshoe")
    {
        if (Now < Bot.AlertUntil)
        {
            const float Dist = Distance2D(Feet, Bot.LastSeen);
            if (Dist > 400.f && Dist < 3200.f)
            {
                const FVector Mid((Feet.X + Bot.LastSeen.X) * 0.5f, (Feet.Y + Bot.LastSeen.Y) * 0.5f, Bot.LastSeen.Z);
                UClass* SmokeClass = ClassNamed("Zone_Wraith_E_Smoke_C");
                if (!SmokeClass) SmokeClass = ClassNamed("GameObject_Sarge_E_Smoke_C");
                if (SmokeClass)
                {
                    AActor* Smoke = SpawnActor(SmokeClass, Mid, FRotator(), Bot.Pawn, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
                    if (Smoke)
                    {
                        Smoke->SetReplicates(true);
                        Smoke->SetLifeSpan(12.f);
                        Smoke->ForceNetUpdate();
                        ++Bot.AbilityUses;
                        Bot.NextAbility = Now + 20000;
                        AresLog("[Bot] %d (%s) deployed Smoke", Bot.Index, Code.c_str());
                    }
                }
            }
        }
        return;
    }

    // Raze / Sova / Killjoy: explosive / shock utility toward player in range
    if (Code == "Clay" || Code == "Hunter" || Code == "Killjoy")
    {
        if (Bot.Target && Bot.Target->CachedShooterCharacter && !IsPlayerDead(Bot.Target))
        {
            const FVector TargetLoc = Bot.Target->CachedShooterCharacter->K2_GetActorLocation();
            const float Dist = Distance2D(Eye, TargetLoc);
            if (Dist > 300.f && Dist < 1800.f)
            {
                const float Dmg = 28.f;
                const bool bKilled = Hurt(Bot.Target->CachedShooterCharacter, Dmg, true);
                NotifyHit(Bot.Target->CachedShooterCharacter, Bot.AI, Bot.Pawn, nullptr, Dmg, false, bKilled, TargetLoc, FVector(0.f, 0.f, 1.f), true);
                if (bKilled)
                    KillPlayer(Bot.Target, "bot ability");
                ++Bot.AbilityUses;
                Bot.NextAbility = Now + 18000;
                AresLog("[Bot] %d (%s) used utility damage (%.0f)", Bot.Index, Code.c_str(), Dmg);
            }
        }
    }
}

static bool BreakIce(FBot& Bot, const FVector& Eye, float DeltaTime); // Thorne.inl
static bool ShootDevice(FBot& Bot, const FVector& Eye, float DeltaTime); // Killjoy.inl
static void TickBot(FBot& Bot, bool bActive, float DeltaTime)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Pawn = Bot.Pawn;
    const FVector Center = Pawn->K2_GetActorLocation();
    FVector Feet(Center.X, Center.Y, Center.Z - Bot.HalfHeight - 2.f);
    const FVector Eye(Center.X, Center.Y, Center.Z + 64.f);
    FVector Velocity(0.f, 0.f, 0.f);
    float Pitch = 0.f, Lift = 0.f;
    if (Bot.FlungAt) // projete par l'ultime de Breach : monte, puis retombe au meme endroit
    {
        const float Time = (Now - Bot.FlungAt) / 1000.f;
        Lift = Bot.FlungSpeed * Time - 0.5f * kFlungGravity * Time * Time;
        Feet = Bot.FlungFrom;
        Velocity.Z = Bot.FlungSpeed - kFlungGravity * Time;
        if (Lift <= 0.f && Time > 0.1f)
        {
            Bot.FlungAt = 0;
            Lift = Velocity.Z = 0.f;
        }
        Lift = max(0.f, Lift);
    }

    if (bActive && Now >= Bot.DetainedUntil && !Bot.FlungAt)
    {
        if (Bot.ReloadUntil && Now >= Bot.ReloadUntil)
        {
            Bot.ReloadUntil = 0;
            Bot.Ammo = Bot.Gun->Mag;
        }
        if (Now >= Bot.NextLook)
        {
            Bot.NextLook = Now + 100;
            LookAround(Bot, Eye);
        }
        TickBotAbility(Bot, Feet, Eye, Now);
        if (Bot.Target)
            Fight(Bot, Feet, Eye, DeltaTime, Velocity, Pitch);
        else if (IsBusy(Bot))
        {
            AActor* Bomb = IsDefusing(Bot) ? FindPlantedBomb() : nullptr; // il regarde le spike
            if (Bomb && Distance2D(Bomb->K2_GetActorLocation(), Feet) > 25.f)
                Bot.Yaw = TurnTo(Bot.Yaw, YawTo(Feet, Bomb->K2_GetActorLocation()), 360.f * DeltaTime);
        }
        else if (!BreakIce(Bot, Eye, DeltaTime) && !ShootDevice(Bot, Eye, DeltaTime))
        {
            if (Bot.Ammo < Bot.Gun->Mag / 2 && Now >= Bot.AlertUntil)
                Reload(Bot);
            if (Now >= Bot.NextGoal)
                ChooseGoal(Bot, Feet);
            MoveBot(Bot, Feet, DeltaTime, Velocity);
            if (Velocity.X == 0.f && Velocity.Y == 0.f) // a l'arret : tient un angle
            {
                if (Now < Bot.AlertUntil)
                    Bot.Yaw = TurnTo(Bot.Yaw, YawTo(Feet, Bot.LastSeen), 300.f * DeltaTime);
                else
                {
                    if (Bot.HoldYaw > 900.f)
                        Bot.HoldYaw = WatchYaw(Bot, Feet);
                    Bot.Yaw = TurnTo(Bot.Yaw, Bot.HoldYaw + 22.f * sinf(Now / 1100.f + Bot.Index), 200.f * DeltaTime);
                }
            }
        }
    }

    if (Now < Bot.HeldUntil && !Bot.FlungAt) // il peut viser et tirer, pas avancer
    {
        Feet = FVector(Center.X, Center.Y, Center.Z - Bot.HalfHeight - 2.f);
        Velocity = FVector(0.f, 0.f, 0.f);
    }

    if (Bot.bFiring && Now >= Bot.FireStopAt)
        StopFire(Bot);

    const float Sway = Now < Bot.DazedUntil ? 16.f * sinf(Now / 170.f + Bot.Index) : 0.f; // sonne : il titube
    const FRotator Body(0.f, Bot.Yaw + Sway, 0.f);
    Bot.AI->SetControlRotation(FRotator(Pitch, Bot.Yaw + Sway, 0.f));
    Pawn->RemoteViewPitch = (uint16)(int)(Pitch * 65536.f / 360.f);
    Pawn->K2_SetActorLocationAndRotation(FVector(Feet.X, Feet.Y, Feet.Z + Bot.HalfHeight + 2.f + Lift), Body, false, nullptr, true);
    if (UCharacterMovementComponent* Movement = Pawn->CharacterMovement)
    {
        const EMovementMode Mode = Bot.FlungAt ? EMovementMode::MOVE_Falling : EMovementMode::MOVE_Walking;
        if (Movement->MovementMode != Mode) // sinon anime comme une chute
            Movement->SetMovementMode(Mode, 0);
        Movement->Velocity = Velocity;
        Movement->Acceleration = FVector(Velocity.X * 5.f, Velocity.Y * 5.f, 0.f); // lue par l'animation
    }
}

// --- Spike porte et pose par les bots ---------------------------------------------------
static FPlant BotPlant; // PC reste vide
static FPlant Defuse;   // PC vide si c'est un bot
static uint64 DefuseSaved = 0; // moitie deja faite, comme dans le jeu

static bool IsBusy(FBot& Bot) { return (BotPlant.Start && BotPlant.Character == Bot.Pawn) || (Defuse.Start && Defuse.Character == Bot.Pawn); }

static bool IsDefusing(FBot& Bot) { return Defuse.Start && Defuse.Character == Bot.Pawn; }

static UInteractableUserComponent* GetUser(AShooterCharacter* Character)
{
    UActorComponent* Component = Character->GetComponentByClass(UInteractableUserComponent::StaticClass());
    return Component ? Component->Cast<UInteractableUserComponent>() : nullptr;
}

static void HideSpike(AAresEquippable* Spike)
{
    Spike->SetActorHiddenInGame(true);
    Spike->ForceNetUpdate();
    for (AAresOnGroundEquippable* Ground : GetObjectsOfClass<AAresOnGroundEquippable>())
        if (Ground->GetName().find("Default__") != 0 && !Ground->bActorIsBeingDestroyed && Ground->MyEquippable == Spike)
            Ground->SetActorHiddenInGame(true);
}

static void CancelUse(FPlant& Entry, const char* What, const char* Reason)
{
    AresLog("[Pose] %s annule apres %llu ms: %s", What, GetTickCount64() - Entry.Start, Reason);
    const FPlant Ended = Entry;
    Entry = FPlant();
    if (!Ended.User)
        return;
    SetUsing(Ended.User, nullptr, EUseFinishType::Cancel, -1.f);
    struct { UInteractableUserComponent* User; EUsableCancelReason Reason; } Params{ Ended.User, EUsableCancelReason::Cancelled };
    Broadcast(&Ended.Site->OnUseCanceled, &Params);
}

static void TickBotSpike(AShooterGameState* GameState)
{
    const uint64 Now = GetTickCount64();
    if (BotRole() != EAresTeamRole::Attacker || GameState->Phase != EAresGamePhase::InRound || bBombPlanted || PlantedCheckAt)
        return;

    if (!BotSpike) // au depart de la manche, le spike attend au sol
    {
        for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
            if (IsSpike(Item) && !IsLeaving(Item))
                BotSpike = GroundSpike = Item;
        if (!BotSpike)
            return;
        for (FBot& Bot : Bots)
            if (Bot.Pawn && !Bot.bDead && Carrier < 0)
                Carrier = Bot.Index;
        if (Carrier >= 0)
        {
            HideSpike(BotSpike);
            GroundSpike = nullptr;
            AresLog("[Spike] porte par le bot %d", Carrier);
        }
    }

    if (Carrier >= 0 && (Carrier >= (int)Bots.size() || !Bots[Carrier].Pawn || Bots[Carrier].bDead)) // porteur mort
    {
        if (BotPlant.Start)
            CancelUse(BotPlant, "pose du bot", "mort");
        AShooterCharacter* Body = Carrier < (int)Bots.size() ? Bots[Carrier].Pawn : nullptr;
        Carrier = -1;
        if (Body)
        {
            const FVector At = Body->K2_GetActorLocation();
            FVector Floor(At.X, At.Y, At.Z - 88.f);
            FindFloor(FVector(At.X, At.Y, At.Z - 45.f), Body, BotSpike, Floor);
            if (AAresEquippable* Fresh = SpawnOnGround(BotSpike, Floor, 0.f))
            {
                BotSpike->K2_DestroyActor();
                BotSpike = GroundSpike = Fresh;
                AresLog("[Spike] lache par un bot en (%.0f %.0f %.0f)", Floor.X, Floor.Y, Floor.Z);
                const int Next = NearestBot(Floor);
                if (Next >= 0)
                    Bots[Next].NextGoal = Now + 700;
            }
        }
        return;
    }
    if (GroundSpike)
    {
        const FVector At = GroundSpike->K2_GetActorLocation();
        for (FBot& Bot : Bots)
            if (Bot.Pawn && !Bot.bDead && Carrier < 0 && Distance2D(Bot.Pawn->K2_GetActorLocation(), At) < 130.f)
            {
                Carrier = Bot.Index;
                HideSpike(GroundSpike);
                GroundSpike = nullptr;
                Bot.NextGoal = Now;
                AresLog("[Spike] ramasse par le bot %d", Carrier);
            }
        return;
    }
    if (Carrier < 0 || Plan.Sites.empty())
        return;

    FBot& Bot = Bots[Carrier];
    const FSite& Site = Plan.Sites[Plan.Target % Plan.Sites.size()];
    if (BotPlant.Start)
    {
        if (Bot.Target)
            CancelUse(BotPlant, "pose du bot", "ennemi en vue");
        else if (Now - BotPlant.Start >= BotPlant.Length)
        {
            AresLog("[Pose] spike pose par le bot %d", Carrier);
            Planted = BotPlant;
            BotPlant = FPlant();
            PlantedCheckAt = Now + 100;
            BotSpike->K2_DestroyActor();
            BotSpike = nullptr;
            Planted.Spike = nullptr;
            Carrier = -1;
            for (FBot& Other : Bots)
                Other.NextGoal = min(Other.NextGoal, Now + 1000);
            if (Planted.User)
            {
                SetUsing(Planted.User, nullptr, EUseFinishType::Complete, -1.f);
                Broadcast(&Planted.Site->OnUseSuccessful, &Planted.User);
            }
        }
        return;
    }
    const FVector At = Bot.Pawn->K2_GetActorLocation();
    if (Bot.Target || Now < Bot.DetainedUntil || Distance2D(At, Site.Center) > 260.f || fabsf(At.Z - Site.Center.Z) > 300.f)
        return;
    BotPlant.Character = Bot.Pawn;
    BotPlant.User = GetUser(Bot.Pawn);
    BotPlant.Site = Site.Usable;
    BotPlant.Spike = BotSpike;
    BotPlant.Start = Now;
    BotPlant.Length = 4000;
    AresLog("[Pose] le bot %d commence la pose", Carrier);
    if (BotPlant.User)
    {
        SetUsing(BotPlant.User, BotPlant.Site, EUseFinishType::InUse, GameState->GetServerWorldTimeSeconds());
        Broadcast(&BotPlant.Site->OnUseStarted, &BotPlant.User);
    }
}

// --- Desamorcage, par un joueur (touche d'utilisation maintenue) ou par un bot -------------
// Desamorce : voyant, bips et effets s'arretent, puis l'objet disparait. Le serveur
// d'origine s'en chargeait.
static uint64 BombGoneAt = 0;

static void SilenceBomb()
{
    AActor* Bomb = FindPlantedBomb();
    if (Bomb)
    {
        for (const auto& Entry : BombEffects)
            if (Entry.first->Outer == Bomb)
                SendStop(Entry.first, &Entry.second);
        if (uint8* State = ValueOf<uint8>(Bomb, "BombDefuseState"))
            *State = 3;
        if (bool* Defused = ValueOf<bool>(Bomb, "BombHasBeenDefused"))
            *Defused = true;
        Bomb->ForceNetUpdate();
    }
    AresLog("[Pose] spike eteint: %s, effets=%d", NameOf(Bomb).c_str(), (int)BombEffects.size());
    BombEffects.clear();
    BombGoneAt = GetTickCount64() + 1500;
}

static void TickDefuse(AShooterGameMode* GameMode, AShooterGameState* GameState)
{
    const uint64 Now = GetTickCount64();
    if (BombGoneAt && Now >= BombGoneAt)
    {
        BombGoneAt = 0;
        AActor* Bomb = bDefused ? FindPlantedBomb() : nullptr;
        if (Bomb)
        {
            AresLog("[Pose] spike desamorce retire");
            Bomb->K2_DestroyActor();
        }
    }
    if (!bBombPlanted)
        DefuseSaved = 0;
    if (bDefused) // le blueprint termine peut-etre la manche lui-meme
    {
        UBaseGameStateComponent* State = GetRoundState();
        if (DefusedAt && Now - DefusedAt > 300 && State)
        {
            DefusedAt = 0;
            UBaseGameStateComponent* Next = FindState(GameMode, EAresGamePhase::RoundEnding);
            if (State->GamePhase == EAresGamePhase::InRound && Next)
                GoToState(State, Next);
        }
        return;
    }
    if (!bBombPlanted || PlantedCheckAt || GameState->Phase != EAresGamePhase::InRound)
    {
        if (Defuse.Start)
            CancelUse(Defuse, "desamorcage", "manche finie");
        return;
    }
    AActor* Bomb = FindPlantedBomb();
    if (!Bomb)
    {
        Defuse = FPlant();
        return;
    }
    const FVector At = Bomb->K2_GetActorLocation();
    auto Near = [&](AShooterCharacter* Character, float Range) {
        const FVector Feet = Character->K2_GetActorLocation();
        return Distance2D(Feet, At) < Range && fabsf(Feet.Z - At.Z) < 250.f;
    };
    auto Holds = [&](AShooterPlayerController* PC) {
        UAresInputStateComponent* Input = GetInput(PC->CachedShooterCharacter);
        return IsKeyDown(Input, kUseKey) || IsKeyDown(Input, kSpikeKey);
    };

    if (Defuse.Start)
    {
        const char* Reason = nullptr;
        if (Defuse.PC)
        {
            bool bPresent = false;
            for (AShooterPlayerController* PC : GetPlayers())
                bPresent |= PC == Defuse.PC && PC->CachedShooterCharacter == Defuse.Character;
            if (!bPresent)
            {
                Defuse = FPlant();
                return;
            }
            Reason = IsPlayerDead(Defuse.PC) ? "mort" : !Holds(Defuse.PC) ? "touche relachee" : !Near(Defuse.Character, 230.f) ? "trop loin" : nullptr;
        }
        else
        {
            FBot* Owner = nullptr;
            for (FBot& Bot : Bots)
                if (Bot.Pawn && Bot.Pawn == Defuse.Character)
                    Owner = &Bot;
            Reason = !Owner || Owner->bDead ? "mort" : Owner->Target ? "ennemi en vue" : nullptr;
        }
        if (Now - Defuse.Start >= Defuse.Length / 2)
            DefuseSaved = Defuse.Length / 2;
        if (Reason)
        {
            CancelUse(Defuse, "desamorcage", Reason);
            return;
        }
        if (Now - Defuse.Start < Defuse.Length)
            return;
        FPlant Done = Defuse;
        Defuse = FPlant();
        bDefused = true; // avant les appels : ils peuvent finir la manche
        DefusedAt = Now;
        AresLog("[Pose] spike desamorce par %s", Done.PC ? "le joueur" : "un bot");
        if (Done.PC)
            AddUltimatePoint(Done.PC, "desamorcage");
        if (Done.User)
        {
            SetUsing(Done.User, nullptr, EUseFinishType::Complete, -1.f);
            Broadcast(&Done.Site->OnUseSuccessful, &Done.User);
        }
        SilenceBomb();
        return;
    }

    static UUsableComponent* Usable = nullptr; // retenu : la recherche coutait 7 ms a chaque image
    static int UsableIndex = -1;
    if (!Usable || UObject::GObjects->GetByIndex(UsableIndex) != Usable || Usable->GetOwner() != Bomb)
    {
        Usable = nullptr;
        for (UUsableComponent* Candidate : GetObjectsOfClass<UUsableComponent>())
            if (Candidate->GetOwner() == Bomb)
                Usable = Candidate;
        UsableIndex = Usable ? Usable->Index : -1;
    }
    if (!Usable)
        return;
    auto Begin = [&](AShooterPlayerController* PC, AShooterCharacter* Character) {
        Defuse.PC = PC;
        Defuse.Character = Character;
        Defuse.User = GetUser(Character);
        Defuse.Site = Usable;
        Defuse.Length = 7000;
        Defuse.Start = Now - DefuseSaved;
        AresLog("[Pose] desamorcage commence par %s (deja %llu ms)", PC ? "le joueur" : "un bot", DefuseSaved);
        if (Defuse.User)
        {
            SetUsing(Defuse.User, Usable, EUseFinishType::InUse, GameState->GetServerWorldTimeSeconds() - DefuseSaved / 1000.f);
            Broadcast(&Usable->OnUseStarted, &Defuse.User);
        }
    };
    for (AShooterPlayerController* PC : GetPlayers())
        if (!IsPlayerDead(PC) && GetPlayerRole(GameState, PC) == EAresTeamRole::Defender && Near(PC->CachedShooterCharacter, 180.f) && Holds(PC))
        {
            Begin(PC, PC->CachedShooterCharacter);
            return;
        }
    if (BotRole() == EAresTeamRole::Defender)
        for (FBot& Bot : Bots)
            if (Bot.Pawn && !Bot.bDead && !Bot.Target && Now >= Bot.CoverUntil && Now >= Bot.DetainedUntil && Near(Bot.Pawn, 130.f))
            {
                Begin(nullptr, Bot.Pawn);
                return;
            }
}

static void TickBotsUnsafe()
{
    static uint64 Last = 0;
    const uint64 Now = GetTickCount64();
    const float DeltaTime = min(0.1f, (Now - Last) / 1000.f);
    if (Now == Last) // horloge pas encore avancee
        return;
    Last = Now;

    AShooterGameMode* GameMode = GetGameMode();
    AShooterGameState* GameState = GetGameState();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    if (Players.empty())
        return;
    if (SpawnBotsAt && Now >= SpawnBotsAt)
    {
        SpawnBotsAt = 0;
        SpawnBots();
    }
    for (FBot& Bot : Bots) // joueur parti : pointeur perime
        if (Bot.Target && std::find(Players.begin(), Players.end(), Bot.Target) == Players.end())
            Bot.Target = nullptr;

    const bool bActive = GameState->Phase == EAresGamePhase::InRound;
    const std::vector<UObject*> Shots = std::move(PendingShots);
    PendingShots.clear();
    for (UObject* Weapon : Shots)
    {
        ShowPlayerFire(Weapon);
        ShotFired(Weapon);
    }
    TickPlayerFires(Players);
    int Alive = 0, Total = 0;
    static uint64 LastLivePush = 0;
    const bool bPushLive = (Now - LastLivePush >= 150);
    if (bPushLive) LastLivePush = Now;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn)
            continue;
        ++Total;
        if (Bot.bDead)
        {
            if (bPushLive) {
                float lnx = 0.5f, lny = 0.5f;
                WorldToNorm(Bot.Pawn->K2_GetActorLocation(), lnx, lny);
                Nihon_UpdateBotLivePos(Bot.Index, lnx, lny, false);
            }
            continue;
        }
        ++Alive;
        TickBot(Bot, bActive, DeltaTime);
        if (bPushLive) {
            float lnx = 0.5f, lny = 0.5f;
            WorldToNorm(Bot.Pawn->K2_GetActorLocation(), lnx, lny);
            Nihon_UpdateBotLivePos(Bot.Index, lnx, lny, true);
        }
    }
    TickBotSpike(GameState);
    TickDefuse(GameMode, GameState);
    TickUseEffect();

    // Une equipe entiere eliminee : la manche se termine. Exception : des attaquants morts
    // apres la pose. Il reste alors a desamorcer.
    static uint64 EndAt = 0;
    bool bPlayersDead = true;
    for (AShooterPlayerController* PC : Players)
        bPlayersDead &= IsPlayerDead(PC);
    const bool bBotsAttack = BotRole() == EAresTeamRole::Attacker;
    const bool bBotsOut = !Alive && (!bBombPlanted || !bBotsAttack);
    const bool bPlayersOut = bPlayersDead && (!bBombPlanted || bBotsAttack);
    const bool bOver = bActive && Total && !bDefused && !PlantedCheckAt && (bBotsOut || bPlayersOut);
    if (!bOver)
        EndAt = 0;
    else if (!EndAt)
        EndAt = Now + 1000;
    else if (Now >= EndAt)
    {
        EndAt = Now + 5000;
        UBaseGameStateComponent* State = GetRoundState();
        UBaseGameStateComponent* Next = FindState(GameMode, EAresGamePhase::RoundEnding);
        AresLog("[Bot] fin de manche: bots en vie=%d, joueurs elimines=%d", Alive, (int)bPlayersDead);
        if (State && Next && State != Next)
            GoToState(State, Next);
    }
}

// --- Spike pose : preparation et explosion ----------------------------------------------
static void CallBomb(AActor* Bomb, const char* Name)
{
    UFunction* Function = Bomb->Class->FindFunction(Name);
    if (!Function)
    {
        AresLog("[Pose] %s: fonction introuvable", Name);
        return;
    }
    // Les parametres d'un blueprint ne sont connus qu'ici : on les remplit d'apres leur type.
    static uint8 Parms[0x1000];
    memset(Parms, 0, sizeof(Parms));
    for (UField* Field = Function->Children; Field; Field = Field->Next)
    {
        if (!Field->IsA(UProperty::StaticClass()))
            continue;
        UProperty* Property = (UProperty*)Field;
        if (!(Property->PropertyFlags & 0x80) || Property->Offset + Property->ElementSize > (int)sizeof(Parms)) // CPF_Parm
            continue;
        const std::string Type = Field->Class->GetName(), Label = Field->GetName();
        uint8* Slot = Parms + Property->Offset;
        std::string Value = "vide";
        if (Type == "ObjectProperty" && !(Property->PropertyFlags & 0x400))
        {
            UClass* Wanted = ((UObjectProperty*)Field)->PropertyClass;
            UObject* Site = Planted.Site ? Planted.Site->GetOwner() : nullptr;
            for (UObject* Candidate : std::initializer_list<UObject*>{ Planted.Character, Planted.PC, Planted.PC ? Planted.PC->PlayerState : nullptr, Site, Planted.User, Planted.Site })
                if (Candidate && Wanted && Candidate->IsA(Wanted) && Label.find("efus") == std::string::npos)
                {
                    *(UObject**)Slot = Candidate;
                    Value = Candidate->GetName();
                    break;
                }
        }
        else if (Type == "FloatProperty" && (Label.find("Time") != std::string::npos || Label.find("Duration") != std::string::npos || Label.find("Fuse") != std::string::npos))
        {
            *(float*)Slot = 45.f;
            Value = "45";
        }
        else if (Type == "StructProperty" && Property->ElementSize == 0x30)
        {
            const FTransform Transform = Bomb->GetTransform();
            memcpy(Slot, &Transform, 0x30);
            Value = "position";
        }
        AresLog("[Pose]   %s: %s %s (%d octets) = %s", Name, Type.c_str(), Label.c_str(), Property->ElementSize, Value.c_str());
    }
    Bomb->ProcessEvent(Function, Parms);
    AresLog("[Pose] %s appelee", Name);
}

static AActor* PreparedBomb = nullptr;
static AActor* ExplodedBomb = nullptr;

static void KillBlastVictims()
{
    const std::vector<AActor*> Victims = std::move(BlastVictims);
    BlastVictims.clear();
    const EAresGamePhase Phase = GetGameState()->Phase;
    if (Phase != EAresGamePhase::InRound && Phase != EAresGamePhase::RoundEnding) // manche suivante deja la
        return;
    for (AActor* Victim : Victims)
    {
        for (FBot& Bot : Bots)
            if (Bot.Pawn == Victim && !Bot.bDead)
                HitBot(Bot, nullptr, nullptr, 999.f, false, Bot.Pawn->K2_GetActorLocation(), FVector(0.f, 0.f, 1.f));
        for (AShooterPlayerController* PC : GetPlayers())
            if (PC->CachedShooterCharacter == Victim && !IsPlayerDead(PC) && Hurt(PC->CachedShooterCharacter, 999.f, true))
                KillPlayer(PC, "l'explosion (portee du jeu)");
    }
}

static void TickBombUnsafe()
{
    if (!BlastVictims.empty())
        KillBlastVictims();
    if (!bBombPlanted)
    {
        PreparedBomb = ExplodedBomb = nullptr;
        return;
    }
    static uint64 LastTick = 0;
    const uint64 Now = GetTickCount64();
    if (Now - LastTick < 100 || PlantedCheckAt || bDefused)
        return;
    LastTick = Now;
    if (PreparedBomb && (ExplodedBomb || Now - BombPlantedAt < 44600))
        return;
    AActor* Bomb = FindPlantedBomb();
    if (!Bomb)
        return;
    if (!PreparedBomb)
    {
        PreparedBomb = Bomb;
        CallBomb(Bomb, "InitializeBomb");
        return;
    }
    ExplodedBomb = Bomb; // note avant l'appel : une seule tentative
    AresLog("[Pose] explosion");
    CallBomb(Bomb, "AuthExplode");
    const FVector At = Bomb->K2_GetActorLocation();
    for (FBot& Bot : Bots)
        if (Bot.Pawn && !Bot.bDead && Distance2D(Bot.Pawn->K2_GetActorLocation(), At) < 1800.f)
            HitBot(Bot, nullptr, nullptr, 999.f, false, Bot.Pawn->K2_GetActorLocation(), FVector(0.f, 0.f, 1.f));
    for (AShooterPlayerController* PC : GetPlayers())
        if (!IsPlayerDead(PC) && Distance2D(PC->CachedShooterCharacter->K2_GetActorLocation(), At) < 1800.f)
        {
            if (Hurt(PC->CachedShooterCharacter, 999.f, true))
                KillPlayer(PC, "l'explosion");
        }
}

// Une erreur dans ces fonctions les coupe au lieu d'arreter le serveur.
static bool RunGuarded(void (*Function)())
{
    __try
    {
        Function();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static void TickBots()
{
    static bool bBombBroken = false;
    if (!bBombBroken && !RunGuarded(TickBombUnsafe))
    {
        bBombBroken = true;
        AresLog("[Pose] ERREUR dans le spike pose : preparation et explosion coupees");
    }
    if (!bBotsBroken && !RunGuarded(TickBotsUnsafe))
    {
        bBotsBroken = true;
        AresLog("[Bot] ERREUR : bots coupes jusqu'au prochain lancement");
    }
}

// --- Client : position et mort des autres personnages ------------------------------------
// Animation de finisher en cours : elle remplace celle de mort et doit rester au sol.
static bool HoldFinisher(AShooterCharacter* Character)
{
    UAnimInstance* Anim = Character->Mesh->GetAnimInstance();
    UAnimMontage* Current = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
    if (!Current || Current->GetName().find("Finisher") == std::string::npos)
        return false;
    if (Current->bEnableAutoBlendOut)
        AresLog("[Finisher] %s joue %s", Character->GetName().c_str(), Current->GetName().c_str());
    Current->bEnableAutoBlendOut = false;
    return true;
}

// Rend vrai si une animation de mort joue, celle du jeu ou celle choisie ici.
static bool PlayDeath(AShooterCharacter* Character)
{
    UAresHitReactions* List = Character->DeathReactionObject;
    UClass* Template = Character->DeathReactionTemplateAsset;
    if (!List && Template)
        List = (UAresHitReactions*)Template->DefaultObject;
    UAnimInstance* Anim = Character->Mesh->GetAnimInstance();
    const bool bNative = *(uint8*)(__int64(Character) + 0xD2C) & 1;
    if (!List || !Anim)
    {
        AresLog("[Bot] mort de %s: mort du jeu=%d, liste=%s, animations=%s", Character->GetName().c_str(), (int)bNative, NameOf(List).c_str(), NameOf(Anim).c_str());
        return Character->Mesh->IsSimulatingPhysics(FName());
    }
    std::vector<UAnimMontage*> Front, All;
    for (FAresHitReactionEntry& Entry : List->HitReactions)
    {
        if (!Entry.Anim3P)
            continue;
        if (Anim->Montage_IsPlaying(Entry.Anim3P))
        {
            Entry.Anim3P->bEnableAutoBlendOut = false; // reste au sol
            AresLog("[Bot] mort de %s: animation du jeu %s", Character->GetName().c_str(), Entry.Anim3P->GetName().c_str());
            return true;
        }
        All.push_back(Entry.Anim3P);
        if (Entry.DirectionalDamage == EAresDirectionalDamage::DirectionalDamage_Front && Entry.DamageCategory == EAresDamageCategory::DamageCategory_Ballistic)
            Front.push_back(Entry.Anim3P);
    }
    const std::vector<UAnimMontage*>& Choices = Front.empty() ? All : Front;
    float Length = 0.f;
    UAnimMontage* Montage = Choices.empty() ? nullptr : Choices[rand() % Choices.size()];
    if (Montage)
    {
        Montage->bEnableAutoBlendOut = false;
        Length = Anim->Montage_Play(Montage, 1.f, EMontagePlayReturnType::MontageLength, 0.f, true);
    }
    if (Length <= 0.f && Character->Mesh)
    {
        // Clean ragdoll physics fallback so killed bots fall naturally instead of freezing/vanishing
        Character->Mesh->SetCollisionProfileName(FName(L"Ragdoll"));
        Character->Mesh->SetAllBodiesSimulatePhysics(true);
        Character->Mesh->SetSimulatePhysics(true);
        return true;
    }
    return Length > 0.f;
}

void OnClientKill(const void* Params) // Launch.cpp, apres ClientReceivePlayerKillEvent
{
    AShooterPlayerState* Killer = *(AShooterPlayerState**)Params;
    AShooterPlayerState* Killed = *(AShooterPlayerState**)(__int64(Params) + 8);
    for (AShooterPlayerState* State : { Killer, Killed })
    {
        if (!State)
            continue;
        UBasicCombatStatsComponent* Stats = State->BasicCombatStatsComponent;
        const int Kills = Stats ? Stats->AggregateKills : -1, Deaths = Stats ? Stats->AggregateDeaths : -1;
        ++(State == Killer ? Tallies[State].Kills : Tallies[State].Deaths);
        ShowTally(State); // au cas ou la valeur du serveur n'arriverait pas
        AresLog("[Score] %s: recu %d/%d, affiche %d/%d", State->GetName().c_str(), Kills, Deaths, Stats ? Stats->AggregateKills : -1, Stats ? Stats->AggregateDeaths : -1);
    }
}

// Le bouclier du joueur arrive a part du message de degats : controle un peu plus tard.
static uint64 ShieldCheckAt = 0;
static void CheckShield(AShooterCharacter* Character)
{
    if (!ShieldCheckAt || GetTickCount64() < ShieldCheckAt || !Character)
        return;
    ShieldCheckAt = 0;
    UDamageSectionComponent* Shield = GetSection(Character, EDamageSectionType::Shield);
    UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
    const float Shown = Character->GetShield();
    AresLog("[Degats] vu par le joueur: bouclier %.0f (affiche %.0f), vie %.0f", Shield ? Shield->Life : -1.f, Shown, Health ? Health->Life : -1.f);
    if (Shield && fabsf(Shown - Shield->Life) > 0.5f)
        Shield->OnRep_Life();
}

// Marqueur de touche dessine par la DLL, en plus de ceux du jeu.
static uint64 MarkerAt = 0;
static bool bMarkerKill = false, bMarkerHead = false;

void OnClientDamage(UObject* Handler, const void* Params) // Launch.cpp, apres NotifyDamage_Point
{
    const FNetworkedPointDamageResponseData& Data = *(const FNetworkedPointDamageResponseData*)Params;
    UWorld* World = UWorld::GetWorld();
    APlayerController* Local = World ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    static int Lines = 0;
    if (Lines++ < 60)
        AresLog("[Degats] recu par le client: %s %.0f, mortel=%d, tete=%d, tireur=%s, type=%s", NameOf(Handler ? Handler->Outer : nullptr).c_str(), Data.DamageDealt, (int)Data.bDamageKilledTarget,
            (int)(Data.RegionalDamage == EAresRegionalDamage::RegionalDamage_Headshot), NameOf(Data.EventInstigatorPawn).c_str(), NameOf((UClass*)Data.DamageType).c_str());
    if (Local && Local->Pawn && Handler && Handler->Outer == Local->Pawn)
        ShieldCheckAt = GetTickCount64() + 400;
    if (!Local || !Local->Pawn || Data.EventInstigatorPawn != Local->Pawn || !Handler || Handler->Outer == Local->Pawn)
        return;
    MarkerAt = GetTickCount64();
    bMarkerKill = Data.bDamageKilledTarget;
    bMarkerHead = Data.RegionalDamage == EAresRegionalDamage::RegionalDamage_Headshot;
    if (AShooterHUD* Hud = Local->MyHUD ? Local->MyHUD->Cast<AShooterHUD>() : nullptr)
        Hud->NotifyEnemyHit();
}

void DrawHitMarker(UObject* Object) // Launch.cpp, pendant le dessin du HUD
{
    const uint64 Age = GetTickCount64() - MarkerAt, Life = bMarkerKill ? 450 : 200;
    if (!MarkerAt || Age >= Life)
        return;
    AHUD* Hud = Object ? Object->Cast<AHUD>() : nullptr;
    if (!Hud || !Hud->Canvas)
        return;
    const float Scale = Hud->Canvas->SizeY / 1080.f, X = Hud->Canvas->SizeX * 0.5f, Y = Hud->Canvas->SizeY * 0.5f;
    const float Inner = 7.f * Scale, Outer = (bMarkerKill ? 19.f : 14.f) * Scale;
    FLinearColor Color{};
    Color.R = 1.f;
    Color.G = bMarkerKill ? 0.15f : bMarkerHead ? 0.8f : 1.f;
    Color.B = bMarkerKill || bMarkerHead ? 0.15f : 1.f;
    Color.A = 1.f - 0.7f * Age / Life;
    for (int SideX = -1; SideX <= 1; SideX += 2)
        for (int SideY = -1; SideY <= 1; SideY += 2)
            Hud->DrawLine(X + SideX * Inner, Y + SideY * Inner, X + SideX * Outer, Y + SideY * Outer, Color, 2.f * Scale);
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        AresLog("[Degats] marqueur dessine sur %s (%dx%d)", Hud->GetName().c_str(), Hud->Canvas->SizeX, Hud->Canvas->SizeY);
    }
}

// Un corps sans collision n'est pas trouve par l'ultime de Cypher : seule sa capsule reste
// detectable, sans rien arreter. L'age du corps n'est plus tenu par l'exe non plus.
static void OpenCorpse(AShooterCharacter* Character)
{
    UActorComponent* Component = Character->GetComponentByClass(UCorpseExploitationComponent::StaticClass());
    UCorpseExploitationComponent* Corpse = Component ? Component->Cast<UCorpseExploitationComponent>() : nullptr;
    if (!Corpse || !Character->CapsuleComponent)
    {
        AresLog("[Cypher] %s: corps sans composant", Character->GetName().c_str());
        return;
    }
    for (UPrimitiveComponent* Part : GetObjectsOfClass<UPrimitiveComponent>())
        if (Part->Outer == Character && Part != Character->CapsuleComponent)
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Character->CapsuleComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Character->CapsuleComponent->SetCollisionResponseToAllChannels(ECollisionResponse::ECR_Ignore);
    Character->CapsuleComponent->SetCollisionResponseToChannel(ECollisionChannel::ECC_Pawn, ECollisionResponse::ECR_Overlap);
    Character->SetActorEnableCollision(true);
    Corpse->bCanBeExploited = true; // d'abord : sinon l'age rendu vaut toujours 0
    Corpse->TimeOfDeath = 1.f;       // l'age donne alors l'heure du jeu
    Corpse->TimeOfDeath = Corpse->GetCorpseAge() + 1.f;
    AresLog("[Cypher] corps de %s: utilisable=%d, age=%.1f", Character->GetName().c_str(), (int)Corpse->CanExploit(), Corpse->GetCorpseAge());
}

static bool IsMyTeam(APlayerState* Mine, AShooterPlayerState* Other)
{
    AShooterPlayerState* Me = Mine ? Mine->Cast<AShooterPlayerState>() : nullptr;
    UBombTeamComponent* A = Me && Me->TeamComponent ? Me->TeamComponent->Cast<UBombTeamComponent>() : nullptr;
    UBombTeamComponent* B = Other->TeamComponent ? Other->TeamComponent->Cast<UBombTeamComponent>() : nullptr;
    return A && B && A->Team != EAresTeam::AresTeam_Invalid && A->Team == B->Team;
}

// --- Mort du jeu pour les joueurs (client) ------------------------------------------------
// 0x1CF9520 = suite native de la mort : corps, collisions, camera de mort, abonnes. Le jeu
// recree ensuite un personnage ; ici le meme resert, donc on note tout ce que la mort change
// et on le remet quand le GS rend la vie.
struct FNativeDeath
{
    int Index = -1;
    uint64 At = 0;
    ECollisionResponse Capsule[32], Mesh[32];
    ECollisionEnabled CapsuleOn, MeshOn;
    FName MeshProfile;
    FVector MeshAt;
    FRotator MeshTurn;
    uint8 CapsuleFlags = 0, Camera = 0;
    float Perch = 0.f, Awake = 0.f;
};
static std::unordered_map<AShooterCharacter*, FNativeDeath> NativeDeaths;
static bool bKeepItems = false; // les objets d'un joueur ne passent pas dans leur etat "mort"

static bool IsNativelyDead(AShooterCharacter* Character)
{
    auto It = NativeDeaths.find(Character);
    return It != NativeDeaths.end() && It->second.Index == Character->Index;
}

// Coequipier regarde par sa pov : le jeu montre alors ses bras et son arme de premiere personne
// et cache son corps (verifie a chaque image par 0x1D05280).
static AShooterCharacter* FirstPersonMate = nullptr;
static bool (*IsFirstPersonOG)(AShooterCharacter* Character);
static bool IsFirstPerson(AShooterCharacter* Character)
{
    return (Character && Character == FirstPersonMate) || IsFirstPersonOG(Character);
}

static bool IsComingBack(AShooterCharacter* Character) // joueur : soi-meme ou un coequipier
{
    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    if (!Local)
        return false;
    if (Character == Local->Pawn)
        return true;
    AShooterPlayerState* State = Character->PlayerState ? Character->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    return State && IsMyTeam(Local->PlayerState, State);
}

static void (*PawnDeathOG)(AAresEquippable* Item);
static void PawnDeath(AAresEquippable* Item)
{
    if (!bKeepItems)
        PawnDeathOG(Item);
}

static void (*NativeDeathOG)(AShooterCharacter* Character, UDamageResponse* Response);
static void NativeDeath(AShooterCharacter* Character, UDamageResponse* Response)
{
    if (Character == FirstPersonMate) // son corps doit tomber
        FirstPersonMate = nullptr;
    const bool bAgain = *(uint8*)(__int64(Character) + 0xD2C) & 1;
    if (bAgain || !Character->CapsuleComponent || !Character->Mesh || !Character->CharacterMovement || !IsComingBack(Character))
        return NativeDeathOG(Character, Response);

    FNativeDeath Saved;
    Saved.Index = Character->Index;
    Saved.At = GetTickCount64();
    for (int i = 0; i < 32; ++i)
    {
        Saved.Capsule[i] = Character->CapsuleComponent->GetCollisionResponseToChannel((ECollisionChannel)i);
        Saved.Mesh[i] = Character->Mesh->GetCollisionResponseToChannel((ECollisionChannel)i);
    }
    Saved.CapsuleOn = Character->CapsuleComponent->GetCollisionEnabled();
    Saved.MeshOn = Character->Mesh->GetCollisionEnabled();
    Saved.MeshProfile = Character->Mesh->GetCollisionProfileName();
    Saved.MeshAt = Character->Mesh->RelativeLocation;
    Saved.MeshTurn = Character->Mesh->RelativeRotation;
    Saved.CapsuleFlags = *(uint8*)(__int64(Character->CapsuleComponent) + 0x2E8);
    Saved.Camera = *(uint8*)(__int64(Character) + 0xED0);
    Saved.Perch = Character->CharacterMovement->PerchRadiusThreshold;
    Saved.Awake = *(float*)(__int64(Character) + 0xE54);
    NativeDeaths[Character] = Saved;

    // Le personnage resert : la camera de mort repart de zero a chaque fois.
    *(float*)(__int64(Character) + 0xF40) = *(float*)(__int64(Character) + 0xF44) = 0.f;
    bKeepItems = true;
    NativeDeathOG(Character, Response);
    bKeepItems = false;
    // Elle finit par un fondu au noir qui reste en place (0x1D03013) : le jeu compte sur le
    // personnage suivant pour l'enlever. On le marque comme deja fait.
    *(uint8*)(__int64(Character) + 0xF48) = 1;
    AresLog("[Mort] %s: mort du jeu, camera %d -> %d, corps physique=%d, profil %s -> %s", Character->GetName().c_str(), (int)Saved.Camera, (int)*(uint8*)(__int64(Character) + 0xED0),
        (int)Character->Mesh->IsSimulatingPhysics(FName()), Saved.MeshProfile.ToString().c_str(), Character->Mesh->GetCollisionProfileName().ToString().c_str());
}

static void BringBack(AShooterCharacter* Character, const FNativeDeath& Saved)
{
    *(uint32*)(__int64(Character) + 0xD2C) &= ~1u; // bIsDying
    *(float*)(__int64(Character) + 0xE54) = Saved.Awake;
    Character->ServerCosmeticDeathTimestamp = -1.f;
    USkeletalMeshComponent* Mesh = Character->Mesh;
    UCapsuleComponent* Capsule = Character->CapsuleComponent;
    if (Mesh->IsSimulatingPhysics(FName()))
    {
        Mesh->SetAllBodiesSimulatePhysics(false);
        Mesh->SetSimulatePhysics(false);
        Mesh->K2_AttachToComponent(Capsule, FName(), EAttachmentRule::KeepRelative, EAttachmentRule::KeepRelative, EAttachmentRule::KeepRelative, false);
    }
    Mesh->SetCollisionProfileName(Saved.MeshProfile);
    for (int i = 0; i < 32; ++i)
    {
        Capsule->SetCollisionResponseToChannel((ECollisionChannel)i, Saved.Capsule[i]);
        if (Mesh->GetCollisionResponseToChannel((ECollisionChannel)i) != Saved.Mesh[i])
            Mesh->SetCollisionResponseToChannel((ECollisionChannel)i, Saved.Mesh[i]);
    }
    Capsule->SetCollisionEnabled(Saved.CapsuleOn);
    Mesh->SetCollisionEnabled(Saved.MeshOn);
    *(uint8*)(__int64(Capsule) + 0x2E8) = Saved.CapsuleFlags;
    Mesh->K2_SetRelativeLocationAndRotation(Saved.MeshAt, Saved.MeshTurn, false, nullptr, true);
    Character->SetActorEnableCollision(true);
    Character->CharacterMovement->PerchRadiusThreshold = Saved.Perch;
    if (Character->CharacterMovement->MovementMode == EMovementMode::MOVE_None)
        Character->CharacterMovement->SetMovementMode(EMovementMode::MOVE_Walking, 0);
    if (UAnimInstance* Anim = Mesh->GetAnimInstance())
        Anim->Montage_Stop(0.f, nullptr);

    UDamageableComponent* Handler = Character->DamageHandler;
    Handler->bAlive = true;
    Handler->KillingDamageResponse = nullptr;
    for (uint8& Valid : Handler->CachedLifeValid)
        Valid = 0;
    Handler->OnRep_Alive(); // previent les abonnes du jeu : OnRespawn, OnAliveStateChanged

    bool bCollision = true;
    ((void (*)(void*, void*))(ImageBase + 0x12B9550))((void*)(__int64(Character) + 0xA70), &bCollision); // OnCollisionChangedFromDeath
    ((void (*)(AShooterCharacter*, uint8))(ImageBase + 0x1CFE610))(Character, Saved.Camera);
    *(uint8*)(__int64(Character) + 0xEA8) = 0; // exit 3rd-person death camera
    ((void (*)(AShooterCharacter*))(ImageBase + 0x1CF71C0))(Character); // restore 1P arms

    if (AShooterPlayerState* PS = Character->PlayerState ? Character->PlayerState->Cast<AShooterPlayerState>() : nullptr)
    {
        const FSpawnedCharacterState Old = PS->SpawnedCharacterState;
        PS->SpawnedCharacterState.bIsAlive = true;
        PS->SpawnedCharacterState.SpawnedCharacter = Character;
        PS->OnRep_SpawnedCharacterState(Old);
    }
    if (Character->Inventory)
    {
        Character->Inventory->OnRep_ItemSlots();
        Character->Inventory->OnRep_EquippableChange();
        Character->OnInventoryItemsChanged();
    }
    AresLog("[Nihon][Respawn] %s restored (hp=%.0f)", Character->GetName().c_str(), Character->GetHealth());
}

static void TickNativeDeaths()
{
    for (auto It = NativeDeaths.begin(); It != NativeDeaths.end();)
    {
        AShooterCharacter* Character = It->first;
        const FNativeDeath Saved = It->second;
        if (UObject::GObjects->GetByIndex(Saved.Index) != Character || Character->bActorIsBeingDestroyed)
        {
            It = NativeDeaths.erase(It);
            continue;
        }
        // La camera de mort ne se termine pas : sa fin fige et cache le corps, qui doit resservir.
        float& Elapsed = *(float*)(__int64(Character) + 0xF44);
        Elapsed = min(Elapsed, *(float*)(__int64(Character) + 0xF1C));
        UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
        if (GetTickCount64() - Saved.At < 1500 || !Health || Health->Life <= 1.f) // la vie arrive un peu apres le message
        {
            ++It;
            continue;
        }
        It = NativeDeaths.erase(It);
        BringBack(Character, Saved);
    }
}

static bool IsDown(AShooterCharacter* Character) // valeur reservee par Hurt
{
    if (IsNativelyDead(Character))
        return true;
    UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
    return Health && Health->Life > 0.f && Health->Life <= 1.f;
}

// Coequipier encore debout, dont un joueur mort regarde la partie. Garde le meme tant qu'il vit.
static AShooterCharacter* FindLivingMate(APlayerController* Local, AShooterCharacter* Current)
{
    AShooterCharacter* Found = nullptr;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return nullptr;
    for (APlayerState* Entry : World->GameState->PlayerArray)
    {
        AShooterPlayerState* State = Entry ? Entry->Cast<AShooterPlayerState>() : nullptr;
        AShooterCharacter* Character = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
        if (!Character || State == Local->PlayerState || Character == Local->Pawn || Character->bActorIsBeingDestroyed || !State->SpawnedCharacterState.bIsAlive || !IsMyTeam(Local->PlayerState, State) || IsDown(Character))
            continue;
        if (Character == Current)
            return Character;
        if (!Found)
            Found = Character;
    }
    return Found;
}

// Bandeau du haut : pour le GS un joueur mort reste en vie, donc chaque client l'annonce lui-meme.
static void ShowAlive(AShooterPlayerState* State, bool bAlive)
{
    if (State->SpawnedCharacterState.bIsAlive == bAlive)
        return;
    const FSpawnedCharacterState Old = State->SpawnedCharacterState;
    State->SpawnedCharacterState.bIsAlive = bAlive;
    State->OnRep_SpawnedCharacterState(Old);
}

// --- Mouvement lisse des autres personnages (client) --------------------------------------
// Les positions arrivent par paquets ; on avance a la vitesse recue et on rattrape l'ecart en
// douceur a chaque image, au lieu de sauter d'une position a la suivante.
struct FSmooth
{
    int Index = -1;
    FVector Shown, Sent, Speed;
    double SentAt = 0, Last = 0;
    float Yaw = 0.f, Pitch = 0.f, Worst = 0.f;
    FVector Eye; // oeil calcule par le jeu, par rapport au personnage
    bool bEye = false;
};
static std::unordered_map<AShooterCharacter*, FSmooth> Smooths;

static float TurnGap(float To, float From) // ecart le plus court, -180 a 180
{
    float Gap = fmodf(To - From, 360.f);
    return Gap > 180.f ? Gap - 360.f : Gap < -180.f ? Gap + 360.f : Gap;
}

static void SmoothCharacter(AShooterCharacter* Character)
{
    const FRepMovement& Move = Character->ReplicatedMovement;
    if (Move.Location.X == 0.f && Move.Location.Y == 0.f)
        return;
    FSmooth& Smooth = Smooths[Character];
    USceneComponent* EyeCamera = *(USceneComponent**)(__int64(Character) + 0xED8);
    if (EyeCamera) // avant de deplacer le personnage : les deux datent de la meme image
    {
        const FVector Eye = EyeCamera->K2_GetComponentLocation(), Body = Character->K2_GetActorLocation();
        Smooth.Eye = FVector(Eye.X - Body.X, Eye.Y - Body.Y, Eye.Z - Body.Z);
        Smooth.bEye = fabsf(Smooth.Eye.X) < 45.f && fabsf(Smooth.Eye.Y) < 45.f && Smooth.Eye.Z > 5.f && Smooth.Eye.Z < 120.f;
    }
    const double Now = ScanClock(); // ms
    const float Step = (float)(Now - Smooth.Last) / 1000.f;
    const FVector& To = Move.Location;
    const FVector& Speed = Move.LinearVelocity;
    const bool bFresh = Smooth.Index != Character->Index;
    if (bFresh || To.X != Smooth.Sent.X || To.Y != Smooth.Sent.Y || To.Z != Smooth.Sent.Z || Speed.X != Smooth.Speed.X || Speed.Y != Smooth.Speed.Y || Speed.Z != Smooth.Speed.Z)
    {
        Smooth.Sent = To;
        Smooth.Speed = Speed;
        Smooth.SentAt = Now;
    }
    Smooth.Last = Now;
    const float Age = min((float)(Now - Smooth.SentAt) / 1000.f, 0.1f);
    const bool bAir = *(uint8*)(__int64(Character) + 0x4B8) == 3;
    const FVector Goal(To.X + Speed.X * Age, To.Y + Speed.Y * Age, To.Z + (bAir ? Speed.Z * Age : 0.f));
    const float Pitch = TurnGap(Move.Rotation.Pitch, 0.f);
    const float Gap = bFresh ? 0.f : Distance2D(Smooth.Shown, Goal) + fabsf(Smooth.Shown.Z - Goal.Z);
    if (bFresh || Step > 0.25f || Gap > 400.f) // apparition, retour au depart, teleportation
    {
        Smooth.Index = Character->Index;
        Smooth.Shown = Goal;
        Smooth.Yaw = Move.Rotation.Yaw;
        Smooth.Pitch = Pitch;
        if (bFresh && Character->CharacterMovement) // le lissage du moteur se battrait avec celui-ci
            Character->CharacterMovement->NetworkSmoothingMode = ENetworkSmoothingMode::Disabled;
    }
    else
    {
        Smooth.Worst = max(Smooth.Worst, Gap);
        const float Part = 1.f - expf(-16.f * Step), Turn = 1.f - expf(-25.f * Step);
        FVector& At = Smooth.Shown;
        At = FVector(At.X + Speed.X * Step, At.Y + Speed.Y * Step, At.Z + (bAir ? Speed.Z * Step : 0.f));
        At = FVector(At.X + (Goal.X - At.X) * Part, At.Y + (Goal.Y - At.Y) * Part, At.Z + (Goal.Z - At.Z) * Turn);
        Smooth.Yaw += TurnGap(Move.Rotation.Yaw, Smooth.Yaw) * Turn;
        Smooth.Pitch += (Pitch - Smooth.Pitch) * Turn;
    }
    FRotator Body{};
    Body.Yaw = Smooth.Yaw;
    Character->K2_SetActorLocationAndRotation(Smooth.Shown, Body, false, nullptr, false);

    static std::unordered_map<AShooterCharacter*, uint64> Next;
    static int Lines = 0;
    const uint64 Tick = GetTickCount64();
    if (Lines < 40 && Distance2D(Speed, FVector(0.f, 0.f, 0.f)) > 100.f && Tick >= Next[Character])
    {
        ++Lines;
        Next[Character] = Tick + 15000;
        AresLog("[Lisse] %s: dernier paquet il y a %.0f ms, ecart max %.0f cm, regard=%.0f", Character->GetName().c_str(), Now - Smooth.SentAt, Smooth.Worst, Smooth.Pitch);
        Smooth.Worst = 0.f;
    }
}

// --- Jambes -----------------------------------------------------------------------------
// Pour un personnage lie a un joueur, le jeu choisit repos ou course d'apres l'acceleration
// (0x18AA5F0), que les autres clients ne connaissent pas. On la deduit de la vitesse recue,
// le temps de ce calcul seulement : le deplacement n'est pas touche.
static void (*AnimationTickOG)(UActorComponent* Component, float DeltaTime, uint32 Type, void* Tick); // TickComponent
static void AnimationTick(UActorComponent* Component, float DeltaTime, uint32 Type, void* Tick)
{
    AActor* Owner = *(AActor**)(__int64(Component) + 0xF8);
    AShooterCharacter* Character = Owner && *(uint8*)(__int64(Owner) + 0x1F4) == 1 ? Owner->Cast<AShooterCharacter>() : nullptr;
    UCharacterMovementComponent* Movement = Character ? Character->CharacterMovement : nullptr;
    const FRepMovement* Move = Character ? &Character->ReplicatedMovement : nullptr;
    if (!Movement || (Move->Location.X == 0.f && Move->Location.Y == 0.f) || (*(uint8*)(__int64(Character) + 0xD2C) & 1) || (Character->DamageHandler && !Character->DamageHandler->bAlive))
        return AnimationTickOG(Component, DeltaTime, Type, Tick);

    const FVector Speed = Move->LinearVelocity;
    const FVector OldVelocity = Movement->Velocity, OldAcceleration = Movement->Acceleration;
    const EMovementMode OldMode = Movement->MovementMode;
    const float Pace = sqrtf(Speed.X * Speed.X + Speed.Y * Speed.Y);
    Movement->Velocity = Pace > 5.f ? Speed : FVector(0.f, 0.f, Speed.Z);
    Movement->Acceleration = Pace > 5.f ? FVector(Speed.X / Pace * 2048.f, Speed.Y / Pace * 2048.f, 0.f) : FVector(0.f, 0.f, 0.f);
    const uint8 Sent = *(uint8*)(__int64(Character) + 0x4B8); // ReplicatedMovementMode : 1 = au sol, 3 = en l'air
    if ((Sent == 1 && OldMode == EMovementMode::MOVE_Falling) || (Sent == 3 && OldMode == EMovementMode::MOVE_Walking))
        Movement->MovementMode = (EMovementMode)Sent;

    FRotator& Facing = *(FRotator*)(__int64(Character) + 0xDC8); // FacingControlRotation, regard du personnage
    const FRotator OldFacing = Facing;
    auto Smooth = Smooths.find(Character);
    const bool bSmooth = Smooth != Smooths.end() && Smooth->second.Index == Character->Index;
    Facing.Pitch = bSmooth ? Smooth->second.Pitch : TurnGap(Move->Rotation.Pitch, 0.f);
    Facing.Yaw = bSmooth ? Smooth->second.Yaw : Move->Rotation.Yaw;

    AnimationTickOG(Component, DeltaTime, Type, Tick);
    Movement->Velocity = OldVelocity;
    Movement->Acceleration = OldAcceleration;
    Movement->MovementMode = OldMode;

    static std::unordered_map<AShooterCharacter*, uint64> Next;
    static int Lines = 0;
    const uint64 Now = GetTickCount64();
    if (Pace > 100.f && Lines < 40 && Now >= Next[Character])
    {
        ++Lines;
        Next[Character] = Now + 15000;
        AresLog("[Jambes] %s: vitesse=%.0f (jeu %.0f, acceleration %.0f) mode=%d/%d etat=%d allure=%.0f regard=(%.0f %.0f) avant (%.0f %.0f)", Character->GetName().c_str(), Pace, Distance2D(OldVelocity, FVector(0.f, 0.f, 0.f)),
            Distance2D(OldAcceleration, FVector(0.f, 0.f, 0.f)), (int)OldMode, (int)Sent, (int)*(uint8*)(__int64(Component) + 0x1C8), *(float*)(__int64(Component) + 0x144), Facing.Pitch, Facing.Yaw, OldFacing.Pitch, OldFacing.Yaw);
    }
}

// --- Objet en main des autres joueurs ----------------------------------------------------
// Serveur : seul le message reseau part (CallRemoteFunction, case 73 de la table), pour ne pas
// re-equiper l'objet ici. Client : l'ordre est applique, sauf pour son propre personnage.
static void ShareHeldItem(AShooterPlayerController* PC)
{
    struct FSent { AAresEquippable* Item = nullptr; uint64 Next = 0; };
    static std::unordered_map<AShooterPlayerController*, FSent> Sent;
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    UAresInventory* Inventory = Character ? Character->Inventory : nullptr;
    AAresEquippable* Item = Inventory ? Inventory->CurrentEquippable : nullptr;
    UWorld* World = UWorld::GetWorld();
    if (!Item || Item->bActorIsBeingDestroyed || !World->NetDriver || World->NetDriver->ClientConnections.Num() < 2)
        return;
    FSent& Last = Sent[PC];
    const uint64 Now = GetTickCount64();
    if (Last.Item == Item && Now < Last.Next)
        return;
    static UFunction* Function = nullptr;
    if (!Function)
        Function = Inventory->Class->FindFunction("MulticastCurrentEquippableForServerOwnedActors");
    if (!Function)
        return;
    static int Lines = 0;
    if (Last.Item != Item && Lines++ < 60)
        AresLog("[Main] %s tient %s", Character->GetName().c_str(), Item->GetName().c_str());
    Last.Item = Item;
    Last.Next = Now + 1000; // repete : l'objet n'est pas toujours deja connu de l'autre client
    void* Params = Item;
    (*(bool (***)(UObject*, UFunction*, void*, void*, void*))Inventory)[73](Inventory, Function, &Params, nullptr, nullptr);
}

void OnHeldItem(UObject* Object, const void* Params) // Launch.cpp, client
{
    UAresInventory* Inventory = Object ? Object->Cast<UAresInventory>() : nullptr;
    AAresEquippable* Item = Params ? *(AAresEquippable**)Params : nullptr;
    AShooterCharacter* Character = Inventory && Inventory->Outer ? Inventory->Outer->Cast<AShooterCharacter>() : nullptr;
    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    static int Lines = 0;
    if (!Character || !Local || Character == Local->Pawn || *(uint8*)(__int64(Character) + 0x1F4) != 1)
        return;
    if (!Item || Item->bActorIsBeingDestroyed)
    {
        if (Lines++ < 60)
            AresLog("[Main] %s: objet pas encore recu", Character->GetName().c_str());
        return;
    }
    if (Inventory->CurrentEquippable == Item)
        return;
    if (!Item->MyPawn)
    {
        Item->MyPawn = Character;
        Item->AttributeOwner = Character;
    }
    AAresEquippable* Old = Inventory->CurrentEquippable;
    FPendingEquippableChange Change = Inventory->EquippableChange;
    Change.NewCurrentEquippable = Item;
    ((void (*)(UAresInventory*, FPendingEquippableChange*))(ImageBase + 0x199D650))(Inventory, &Change);
    if (Lines++ < 60)
        AresLog("[Main] %s: %s -> %s: %s", Character->GetName().c_str(), NameOf(Old).c_str(), Item->GetName().c_str(), Inventory->CurrentEquippable == Item ? "ok" : "ECHEC");
}

// --- Silhouette d'un coequipier a travers les murs (client) -------------------------------
// Le jeu regle le contour a l'apparition, quand les equipes ne sont pas encore connues : seule
// l'arme, reglee plus tard, le garde. Le corps visible est MeshCosmetic3P, pas Mesh.
static void ShowMateOutline(APlayerController* Local, AShooterCharacter* Mate)
{
    static std::unordered_map<AShooterCharacter*, uint64> Next;
    static int Lines = 0;
    const uint64 Now = GetTickCount64();
    if (Now < Next[Mate] || Mate == FirstPersonMate || !Local->PlayerState)
        return;
    Next[Mate] = Now + 1000;
    AAresEquippable* Item = Mate->Inventory ? Mate->Inventory->CurrentEquippable : nullptr;
    USkeletalMeshComponent* Gun = Item ? Item->Mesh3P : nullptr;
    const EAresOutlineMode GunMode = Gun ? Gun->GetAresOutlineMode() : EAresOutlineMode::None;
    const EAresOutlineMode Wanted = GunMode == EAresOutlineMode::AlwaysOutline ? GunMode : EAresOutlineMode::Outline;
    USkeletalMeshComponent* Body = Mate->MeshCosmetic3P;
    const int Before = (int)Mate->Mesh->GetAresOutlineMode(), BodyBefore = Body ? (int)Body->GetAresOutlineMode() : -1;
    bool bChanged = false;
    for (USkeletalMeshComponent* Part : { (USkeletalMeshComponent*)Mate->Mesh, Body })
        if (Part && Part->GetAresOutlineMode() != Wanted)
        {
            Part->SetAresOutlineMode(Wanted, false);
            bChanged = true;
        }
    static std::unordered_map<AShooterCharacter*, bool> Told;
    if (Lines < 30 && (bChanged || !Told[Mate]))
    {
        ++Lines;
        Told[Mate] = true;
        AresLog("[Contour] %s: squelette=%d, corps=%d, arme=%d -> %d, visibles=%d/%d", Mate->GetName().c_str(), Before, BodyBefore, (int)GunMode, (int)Wanted, (int)Mate->Mesh->IsVisible(), Body ? (int)Body->IsVisible() : -1);
    }
}
// Coup de couteau sur un coequipier : aucun degat, donc pas de bruit d'impact. Serveur et client.
bool IsFriendlyKnife(const void* Params) // Launch.cpp
{
    AActor* Hit = Params ? ((const FHitResult*)Params)->Actor.Get() : nullptr;
    AShooterCharacter* Victim = Hit ? Hit->Cast<AShooterCharacter>() : nullptr;
    if (!Victim)
        return false;
    bool bFriend = false;
    for (AShooterPlayerController* PC : GetPlayers())
        bFriend |= PC->CachedShooterCharacter == Victim;
    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    AShooterPlayerState* State = Victim->PlayerState ? Victim->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    bFriend |= Local && State && IsMyTeam(Local->PlayerState, State);
    static int Lines = 0;
    if (Lines++ < 30)
        AresLog("[Couteau] touche %s, allie=%d", Victim->GetName().c_str(), (int)bFriend);
    return bFriend;
}

static void ClientCharactersUnsafe()
{
    struct FView { bool bMate = false; UAnimMontage* Fall = nullptr; int Fixes = 0; uint64 DeadAt = 0, SeenAt = 0; bool bRagdoll = false, bHidden = false, bDescribed = false; AActor* Item = nullptr; int ItemIndex = -1; };
    static std::unordered_map<AShooterCharacter*, FView> Views;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return;
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    const uint64 Now = GetTickCount64();
    TickNativeDeaths();
    AShooterCharacter* LocalPawn = Local && Local->Pawn ? Local->Pawn->Cast<AShooterCharacter>() : nullptr;
    CheckShield(LocalPawn);
    if (Local && Local->PlayerState)
    {
        if (AShooterPlayerState* LocalPS = Local->PlayerState->Cast<AShooterPlayerState>())
        {
            if (LocalPawn && !LocalPawn->bActorIsBeingDestroyed && !IsDown(LocalPawn))
            {
                if (!LocalPS->SpawnedCharacterState.bIsAlive || LocalPS->SpawnedCharacterState.SpawnedCharacter != LocalPawn)
                {
                    const FSpawnedCharacterState Old = LocalPS->SpawnedCharacterState;
                    LocalPS->SpawnedCharacterState.bIsAlive = true;
                    LocalPS->SpawnedCharacterState.SpawnedCharacter = LocalPawn;
                    LocalPS->OnRep_SpawnedCharacterState(Old);
                    LocalPS->OnRep_DesiredClass();
                }
            }
        }
    }
    for (APlayerState* Entry : World->GameState->PlayerArray)
    {
        AShooterPlayerState* State = Entry ? Entry->Cast<AShooterPlayerState>() : nullptr;
        AShooterCharacter* Character = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
        if (!Character || !Local || Character == Local->Pawn || State == Local->PlayerState || Character->bActorIsBeingDestroyed || !Character->Mesh)
            continue;
        const bool bNew = Views.find(Character) == Views.end();
        FView& View = Views[Character];
        const FRepMovement& Move = Character->ReplicatedMovement;
        const FVector At = Character->K2_GetActorLocation();
        if (bNew)
            AresLog("[Bot] vu par le client: %s en (%.0f %.0f %.0f), recu (%.0f %.0f %.0f), arme=%s", Character->GetName().c_str(), At.X, At.Y, At.Z, Move.Location.X, Move.Location.Y, Move.Location.Z,
                Character->Inventory ? NameOf(Character->Inventory->CurrentEquippable).c_str() : "None");

        // Allie mort : comme pour soi-meme, le GS lui laisse un point de vie et le ranime a la
        // manche suivante. Son corps tombe, puis disparait.
        if (IsMyTeam(Local->PlayerState, State) && (State->SpawnedCharacterState.bIsAlive || View.bMate))
        {
            const bool bDown = IsDown(Character);
            if (bDown && !View.DeadAt)
            {
                View.DeadAt = Now;
                View.bMate = true;
                Character->ServerCosmeticDeathTimestamp = 0.f;
                View.bHidden = !PlayDeath(Character);
                View.Fall = View.bHidden || !Character->Mesh->GetAnimInstance() ? nullptr : Character->Mesh->GetAnimInstance()->GetCurrentActiveMontage();
                Character->SetActorEnableCollision(false); // on ne se cogne plus dans son corps
                ShowAlive(State, false);
                AresLog("[Allie] %s est mort", Character->GetName().c_str());
                AActor* Item = Character->Inventory ? Character->Inventory->CurrentEquippable : nullptr;
                if (Item && !Item->bHidden)
                {
                    View.Item = Item;
                    View.ItemIndex = Item->Index;
                    Item->SetActorHiddenInGame(true);
                }
            }
            // Le corps reste au sol tant que son animation de mort tient, sinon il se releverait.
            UAnimInstance* Fallen = bDown && View.Fall ? Character->Mesh->GetAnimInstance() : nullptr;
            if (bDown && !Character->bHidden && (!Fallen || !Fallen->Montage_IsActive(View.Fall)))
                Character->SetActorHiddenInGame(true);
            if (bDown) // une nouvelle fiche du GS peut le redire vivant
                ShowAlive(State, false);
            if (!bDown && View.DeadAt)
            {
                View.DeadAt = 0;
                View.bMate = false;
                View.Fall = nullptr;
                Character->SetActorEnableCollision(true);
                ShowAlive(State, true);
                Character->ServerCosmeticDeathTimestamp = -1.f;
                View.bHidden = false;
                Character->SetActorHiddenInGame(false);
                if (UAnimInstance* Anim = Character->Mesh->GetAnimInstance())
                    Anim->Montage_Stop(0.1f, nullptr);
                if (View.Item && UObject::GObjects->GetByIndex(View.ItemIndex) == View.Item && !View.Item->bActorIsBeingDestroyed)
                    View.Item->SetActorHiddenInGame(false);
                View.Item = nullptr;
                AresLog("[Allie] %s est de retour", Character->GetName().c_str());
            }
            if (bDown)
                continue;
        }

        const bool bDead = !State->SpawnedCharacterState.bIsAlive;
        if (bDead)
        {
            if (!View.DeadAt)
                View.DeadAt = Now;
            if (Character->ServerCosmeticDeathTimestamp < 0.f)
                Character->ServerCosmeticDeathTimestamp = 0.f;
            if (!View.bRagdoll && Now - View.DeadAt > 200)
            {
                View.bRagdoll = true;
                View.bHidden = !HoldFinisher(Character) && !PlayDeath(Character);
                Character->SetActorEnableCollision(false);
                AShooterPlayerState* Mine = Local->PlayerState ? Local->PlayerState->Cast<AShooterPlayerState>() : nullptr;
                AShooterCharacter* Me = Mine ? Mine->SpawnedCharacterState.SpawnedCharacter : nullptr;
                if (Me && Me->Class->GetName().find("Gumshoe") == 0)
                    OpenCorpse(Character);
            }
            else if (View.bRagdoll && Now - View.DeadAt < 4000 && HoldFinisher(Character)) // arrive apres
                View.bHidden = false;
            if (View.bHidden && Now - View.DeadAt > 700) // aucune animation : il disparait
                Character->SetActorHiddenInGame(true);
            continue;
        }

        const bool bDying = (*(uint8*)(__int64(Character) + 0xD2C) & 1) || (Character->DamageHandler && !Character->DamageHandler->bAlive);
        if (Character->ServerCosmeticDeathTimestamp >= 0.f && !bDying) // vivant : voir SpawnBot
        {
            AresLog("[Bot] %s: date de mort %.1f effacee", Character->GetName().c_str(), Character->ServerCosmeticDeathTimestamp);
            Character->ServerCosmeticDeathTimestamp = -1.f;
        }
        if (!View.SeenAt)
            View.SeenAt = Now;
        if (!View.bDescribed && Now - View.SeenAt > 40000) // la manche a commence
        {
            View.bDescribed = true;
            AresLog("[Bot] etat vu par le client: %s arme=%s mode=%d vitesse=%.0f animations=%s role=%d", Character->GetName().c_str(), Character->Inventory ? NameOf(Character->Inventory->CurrentEquippable).c_str() : "None",
                Character->CharacterMovement ? (int)Character->CharacterMovement->MovementMode : -1, Character->CharacterMovement ? Distance2D(Character->CharacterMovement->Velocity, FVector(0.f, 0.f, 0.f)) : -1.f,
                NameOf(Character->Mesh->GetAnimInstance()).c_str(), (int)Character->Role);
        }

        SmoothCharacter(Character);
        if (IsMyTeam(Local->PlayerState, State))
            ShowMateOutline(Local, Character);
    }
}

// L'arme d'un bot arrive parfois apres l'ordre de la prendre en main : le jeu retient alors
// "rien en main" pour de bon, et le bot garde la pose sans arme. On redonne l'ordre.
static void ClientBotWeaponsUnsafe()
{
    static std::unordered_map<AShooterCharacter*, uint64> Seen;
    static uint64 Next = 0;
    const uint64 Now = GetTickCount64();
    UWorld* World = UWorld::GetWorld();
    if (Now < Next || !World || !World->GameState)
        return;
    Next = Now + 200;
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    for (APlayerState* Entry : World->GameState->PlayerArray)
    {
        AShooterPlayerState* State = Entry ? Entry->Cast<AShooterPlayerState>() : nullptr;
        AShooterCharacter* Character = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
        if (!Character || !Local || Character == Local->Pawn || State == Local->PlayerState || Character->bActorIsBeingDestroyed || !State->SpawnedCharacterState.bIsAlive)
            continue;
        UAresInventory* Inventory = Character->Inventory;
        if (!Inventory || Inventory->CurrentEquippable)
        {
            Seen.erase(Character);
            continue;
        }
        uint64& Due = Seen[Character];
        if (!Due)
            Due = Now + 600; // laisse d'abord le jeu faire
        if (Now < Due)
            continue;

        AAresEquippable* Gun = Inventory->EquippableChange.NewCurrentEquippable;
        const char* From = "ordre recu";
        for (EAresItemSlot Index : { EAresItemSlot::Primary, EAresItemSlot::Secondary })
        {
            UItemSlot* Slot = Gun ? nullptr : Inventory->ItemSlots[(uint8)Index];
            if (Slot && Slot->Contents)
            {
                Gun = Slot->Contents->Cast<AAresEquippable>();
                From = "inventaire";
            }
        }
        if (!Gun)
        {
            From = "proprietaire";
            for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
                if (Item->Owner == Character && !Item->bActorIsBeingDestroyed && (Item->EquippableSlot == EAresItemSlot::Primary || Item->EquippableSlot == EAresItemSlot::Secondary))
                    Gun = Item;
        }
        Due = Now + 2000;
        static int Lines = 0;
        if (!Gun || Gun->bActorIsBeingDestroyed)
        {
            if (Lines++ < 80)
                AresLog("[Bot] %s: aucune arme trouvee cote client", Character->GetName().c_str());
            continue;
        }
        if (!Gun->MyPawn)
        {
            Gun->MyPawn = Character;
            Gun->AttributeOwner = Character;
        }
        FPendingEquippableChange Change = Inventory->EquippableChange;
        Change.NewCurrentEquippable = Gun;
        ((void (*)(UAresInventory*, FPendingEquippableChange*))(ImageBase + 0x199D650))(Inventory, &Change);
        if (Lines++ < 80)
            AresLog("[Bot] %s prend %s en main (%s): %s", Character->GetName().c_str(), Gun->GetName().c_str(), From, Inventory->CurrentEquippable == Gun ? "ok" : "ECHEC");
    }
}

static void ClientCharacters()
{
    static bool bWeaponsBroken = false;
    if (!bWeaponsBroken && !RunGuarded(ClientBotWeaponsUnsafe))
    {
        bWeaponsBroken = true;
        AresLog("[Bot] ERREUR cote client : mise en main des armes coupee");
    }
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientCharactersUnsafe))
    {
        bBroken = true;
        AresLog("[Bot] ERREUR cote client : suivi des bots coupe");
    }
}

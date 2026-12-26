// Inclus par MatchFlow.cpp, avant la fin de manche. Regles d'une partie :
// credits, sorts payants, points d'ultime, mi-temps apres 12 manches, victoire a 13.

UClass* GetSidearmClass(); // ShooterGameMode.cpp

static const int32 kStartMoney = 800, kMaxMoney = 9000, kWinReward = 3000, kKillReward = 200, kPlantReward = 300;
static const int kHalfRounds = 12, kWinsNeeded = 13;

static int LossStreak[2] = {};    // defaites de suite, par EAresTeam
static bool bMatchOver = false;   // une equipe a gagne : la manche suivante ouvre une nouvelle partie
static bool bFreshLoadout = true; // debut de mi-temps : credits et armes de depart

struct FBotWallet
{
    int32 Money = kStartMoney;
    UClass* Primary = nullptr; // gardees tant que le bot survit
    UClass* Secondary = nullptr;
    float Shield = 0.f;
};
static FBotWallet Wallets[5];

static bool IsPlayerDead(AShooterPlayerController* PC); // Bots.inl, ainsi que les suivants
static void ResetTallies();
static EAresTeamRole BotRole();
static int WantedBots();

static bool RemoveFromSlots(AShooterCharacter* Character, AAresEquippable* Item);

static int32 LossReward(int Streak) { return Streak <= 1 ? 1900 : Streak == 2 ? 2400 : 2900; }
static bool IsPistolRound(int Round) { return Round == 0 || Round == kHalfRounds; }

static int TeamIndex(FAresTeamInfo* Info)
{
    UBombTeamComponent* Team = Info && Info->Team ? Info->Team->Cast<UBombTeamComponent>() : nullptr;
    return Team && Team->Team == EAresTeam::AresTeam_Blue ? 1 : 0;
}

static void AddMoney(AShooterPlayerController* PC, int32 Amount, const char* Why)
{
    SetMoney(PC, min(kMaxMoney, GetMoney(PC) + Amount));
    AresLog("[Credits] +%d (%s), total %d", Amount, Why, GetMoney(PC));
}

static void AddBotMoney(int Index, int32 Amount)
{
    if (Index >= 0 && Index < 5)
        Wallets[Index].Money = min(kMaxMoney, Wallets[Index].Money + Amount);
}

// ---------------------------------------------------------------------------
// Ultime : un point par elimination, mort, pose ou desamorcage.
// ---------------------------------------------------------------------------
static std::unordered_map<AShooterPlayerController*, bool> UltimateUsed;
static std::unordered_map<AShooterPlayerController*, bool> UltimateActive; // kunais en main
static std::unordered_map<AShooterPlayerController*, uint64> DaggerResetAt; // kunais a rendre apres une elimination

static UProperty* FindProperty(UObject* Object, const char* Name); // MatchFlow.cpp

template <typename T>
static T* ValueOf(UObject* Object, const char* Name)
{
    UProperty* Property = Object ? FindProperty(Object, Name) : nullptr;
    return Property ? (T*)(__int64(Object) + Property->Offset) : nullptr;
}

static bool CallSimple(UObject* Object, const char* Name) // fonction de blueprint sans parametre
{
    UFunction* Function = Object ? Object->Class->FindFunction(Name) : nullptr;
    if (!Function)
    {
        AresLog("[Sorts] %s: fonction %s introuvable", NameOf(Object).c_str(), Name);
        return false;
    }
    alignas(16) uint8 Parms[0x200] = {};
    Object->ProcessEvent(Function, Parms);
    return true;
}

static UResourceComponent* GetUltimate(AShooterPlayerController* PC)
{
    UAresInventory* Inventory = PC->CachedShooterCharacter->Inventory;
    UItemSlot* Slot = Inventory ? Inventory->ItemSlots[(uint8)EAresItemSlot::Ultimate] : nullptr;
    if (!Slot || !Slot->Contents)
        return nullptr;
    static std::unordered_map<UObject*, std::pair<UResourceComponent*, int>> Known;
    auto It = Known.find(Slot->Contents);
    if (It != Known.end() && UObject::GObjects->GetByIndex(It->second.second) == It->second.first && It->second.first->Outer == Slot->Contents)
        return It->second.first;
    for (UResourceComponent* Resource : GetObjectsOfClass<UResourceComponent>())
        if (Resource->Outer == Slot->Contents && !Resource->IsA(UAmmoComponent::StaticClass()) && !Resource->IsA(UExternalResourceComponent::StaticClass()))
        {
            Known[Slot->Contents] = { Resource, Resource->Index };
            return Resource;
        }
    return nullptr;
}

static AShooterPlayerState* GetShooterState(AShooterPlayerController* PC)
{
    return PC && PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
}

static void AddUltimatePoint(AShooterPlayerController* PC, const char* Why)
{
    AShooterPlayerState* State = GetShooterState(PC);
    if (!State)
        return;
    State->NumUltimatePoints = min(10, State->NumUltimatePoints + 1);
    ++State->TotalAcquiredUltimatePoints;
    State->ForceNetUpdate();
    AresLog("[Ultime] +1 (%s), total %d, pret=%d", Why, State->NumUltimatePoints, (int)State->IsUltimateReady());
}

// ---------------------------------------------------------------------------
// Sorts : la signature revient a chaque manche, les autres s'achetent et se gardent.
// Ares_Sorts.txt contenant 0, a cote de l'exe : tout est rendu gratuitement.
// ---------------------------------------------------------------------------
static bool AbilitiesAreFree()
{
    static int Free = -1;
    if (Free < 0)
    {
        int Value = 1;
        FILE* File = nullptr;
        if (fopen_s(&File, "Ares_Sorts.txt", "r") == 0 && File)
        {
            if (fscanf_s(File, "%d", &Value) != 1)
                Value = 1;
            fclose(File);
        }
        Free = Value == 0;
        AresLog("[Sorts] %s", Free ? "gratuits (Ares_Sorts.txt)" : "payants");
    }
    return Free == 1;
}

static int32 AbilityPrice(AShooterGameState* GameState, UClass* ItemClass, UEquipmentChargeComponent* Charge)
{
    UAresPurchasableEquippable* Purchasable = FindPurchasable(GameState, ItemClass);
    return Purchasable && Purchasable->Cost > 0 ? Purchasable->Cost : Charge->Cost;
}

static void RefreshAbilities(AShooterGameState* GameState, AShooterPlayerController* PC, bool bReset)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    AShooterPlayerState* State = GetShooterState(PC);
    if (!Character || !Character->Inventory || !State)
        return;
    if (AbilitiesAreFree())
    {
        FillAbilities(PC);
        return;
    }

    // Les points se gardent d'une manche a l'autre et a la mi-temps. Zero au debut de la partie.
    static std::unordered_map<AShooterPlayerController*, bool> Known;
    UResourceComponent* UltimateResource = GetUltimate(PC);
    int32* Daggers = ValueOf<int32>(UltimateResource, "DaggersRemaining");
    const bool bStarted = !Daggers || *Daggers > 0 || UltimateActive[PC]; // sortie puis annulee : rien de perdu
    if (!Known[PC] || (bReset && GameState->RoundNumber == 0))
        State->NumUltimatePoints = State->TotalAcquiredUltimatePoints = 0;
    else if (UltimateUsed[PC] && bStarted)
        State->NumUltimatePoints = 0;
    if (Daggers && *Daggers > 0)
        CallSimple(UltimateResource, "Event Force Depletion");
    Known[PC] = true;
    UltimateUsed[PC] = UltimateActive[PC] = false;
    DaggerResetAt.erase(PC);
    const bool bReady = State->IsUltimateReady();
    UItemSlot* UltimateSlot = Character->Inventory->ItemSlots[(uint8)EAresItemSlot::Ultimate];
    UObject* Ultimate = UltimateSlot ? UltimateSlot->Contents : nullptr;

    for (UActorComponent* Component : GetObjectsOfClass<UActorComponent>())
    {
        UObject* Owner = Component->Outer;
        if (!Owner || !OwnsItem(Character, Owner))
            continue;
        if (UAbilityRechargeComponent* Recharge = Component->Cast<UAbilityRechargeComponent>())
        {
            Recharge->CurrentCharges = max(Recharge->CurrentCharges, Recharge->MaxCharges);
            continue;
        }
        UResourceComponent* Resource = Component->Cast<UResourceComponent>();
        if (!Resource || Resource->IsA(UAmmoComponent::StaticClass()) || Resource->IsA(UExternalResourceComponent::StaticClass()))
            continue;

        const int32 Before = Resource->AuthResourceAmount;
        int32 Wanted = max(1, Before);
        int32 Price = 0;
        UEquipmentChargeComponent* Charge = Resource->Cast<UEquipmentChargeComponent>();
        if (Owner == Ultimate)
            Wanted = bReady ? 1 : 0;
        else if (USignatureAbilityResourceComponent* Signature = Resource->Cast<USignatureAbilityResourceComponent>())
        {
            Wanted = max(1, Charge ? Charge->MaxCharges : 1);
            Signature->AuthSignatureChargeAmount = 0; // eliminations comptees, voir AddSignatureKill
        }
        else if (Charge)
        {
            Price = AbilityPrice(GameState, Owner->Class, Charge);
            const int32 Max = max(1, Charge->MaxCharges);
            Wanted = Price <= 0 ? Max : bReset ? 0 : min(Max, max(0, Before)); // sans prix connu : gratuit
            if (Owner->GetName().find("Ability_Vampire_Q") == 0 || Owner->GetName().find("Ability_Sarge_4") == 0)
                Wanted = max(1, Wanted); // Reyna, Brimstone : une charge offerte par manche
            Charge->ChargesBoughtThisRound = 0;
            Charge->RoundsWaitedForCharges = 0;
            Charge->TotalChargesAllowedToPurchaseThisRound = Max - Wanted;
        }
        if (Before != Wanted)
            SetCharges(Resource, Wanted);
        AresLog("[Sorts] %s: %d -> %d, prix=%d", NameOf(Owner).c_str(), Before, Resource->AuthResourceAmount, Price);
    }
    State->ForceNetUpdate();
    AresLog("[Ultime] %d points, pret=%d", State->NumUltimatePoints, (int)bReady);
}

static bool SellAbility(AShooterGameState* GameState, AShooterPlayerController* PC, AAresItem* Item)
{
    for (UEquipmentChargeComponent* Charge : GetObjectsOfClass<UEquipmentChargeComponent>())
    {
        if (Charge->Outer != Item)
            continue;
        if (Charge->ChargesBoughtThisRound <= 0 || Charge->AuthResourceAmount <= 0)
            return false;
        --Charge->ChargesBoughtThisRound;
        SetCharges(Charge, Charge->AuthResourceAmount - 1);
        SetMoney(PC, min(kMaxMoney, GetMoney(PC) + AbilityPrice(GameState, Item->Class, Charge)));
        AresLog("[Boutique] charge %s rendue: charges=%d argent=%d", NameOf(Item->Class).c_str(), Charge->AuthResourceAmount, GetMoney(PC));
        return true;
    }
    return false;
}

// Points gagnes pendant la manche : l'ultime devient utilisable tout de suite.
static void TickUltimates()
{
    static uint64 Last = 0;
    if (GetTickCount64() - Last < 500 || AbilitiesAreFree())
        return;
    Last = GetTickCount64();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterPlayerState* State = GetShooterState(PC);
        UResourceComponent* Resource = GetUltimate(PC);
        if (!State || !Resource)
            continue;
        int32* Daggers = ValueOf<int32>(Resource, "DaggersRemaining");
        if (Daggers && *Daggers > 0)
        {
            if (!UltimateActive[PC])
                AresLog("[Ultime] en cours, kunais=%d", *Daggers);
            UltimateActive[PC] = true;
            continue;
        }
        if (UltimateActive[PC] && DaggerResetAt.find(PC) == DaggerResetAt.end()) // plus de kunai : les points sont depenses
        {
            UltimateActive[PC] = UltimateUsed[PC] = false;
            State->NumUltimatePoints = 0;
            SetCharges(Resource, 0);
            State->ForceNetUpdate();
            AresLog("[Ultime] terminee, points remis a zero");
        }
        if (!Daggers && UltimateUsed[PC] && Resource->AuthResourceAmount <= 0) // autres agents : charge depensee
        {
            UltimateUsed[PC] = false;
            State->NumUltimatePoints = 0;
            State->ForceNetUpdate();
            AresLog("[Ultime] utilisee, points remis a zero");
        }
        if (UltimateUsed[PC] || !State->IsUltimateReady() || Resource->AuthResourceAmount > 0)
            continue;
        SetCharges(Resource, 1);
        AresLog("[Ultime] pret");
    }
}

// Une elimination au clic gauche rend les kunais. Le jeu le fait au lancer suivant si la
// demande arrive a temps ; sinon on le fait ici.
static void OnDaggerKill(AShooterPlayerController* PC)
{
    if (CallSimple(GetUltimate(PC), "EnableDaggerReset"))
        DaggerResetAt[PC] = GetTickCount64() + 350;
}

static void TickDaggers()
{
    if (DaggerResetAt.empty())
        return;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        auto It = DaggerResetAt.find(PC);
        if (It == DaggerResetAt.end() || GetTickCount64() < It->second)
            continue;
        DaggerResetAt.erase(It);
        UResourceComponent* Resource = GetUltimate(PC);
        const bool* bPending = ValueOf<bool>(Resource, "ShouldDaggersReset");
        if (bPending && *bPending)
            CallSimple(Resource, "PerformReset");
        const int32* Daggers = ValueOf<int32>(Resource, "DaggersRemaining");
        AresLog("[Ultime] kunais rendus apres une elimination: %d", Daggers ? *Daggers : -1);
    }
}

// ---------------------------------------------------------------------------
// Signature (dash) : une charge a chaque manche, puis une autre toutes les deux
// eliminations. Le client allume un point par elimination et annonce la recharge quand
// le compteur revient a zero.
// ---------------------------------------------------------------------------
static USignatureAbilityResourceComponent* GetSignature(AShooterPlayerController* PC)
{
    struct FKnown { USignatureAbilityResourceComponent* Object = nullptr; int Index = -1; uint64 Next = 0; };
    static std::unordered_map<AShooterPlayerController*, FKnown> Cache;
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (!Character->Inventory)
        return nullptr;
    FKnown& Known = Cache[PC];
    if (Known.Object && UObject::GObjects->GetByIndex(Known.Index) == Known.Object && Known.Object->Outer && OwnsItem(Character, Known.Object->Outer))
        return Known.Object;
    Known.Object = nullptr;
    const uint64 Now = GetTickCount64();
    if (Now < Known.Next)
        return nullptr;
    Known.Next = Now + 500;
    for (USignatureAbilityResourceComponent* Signature : GetObjectsOfClass<USignatureAbilityResourceComponent>())
        if (Signature->Outer && OwnsItem(Character, Signature->Outer))
        {
            Known.Object = Signature;
            Known.Index = Signature->Index;
            return Signature;
        }
    return nullptr;
}

static void SetSignatureKills(USignatureAbilityResourceComponent* Signature, int32 Kills)
{
    Signature->AuthSignatureChargeAmount = Kills;
    if (AActor* Owner = Signature->GetOwner())
        Owner->ForceNetUpdate();
}

static void AddSignatureKill(AShooterPlayerController* PC)
{
    USignatureAbilityResourceComponent* Signature = GetSignature(PC);
    if (!Signature)
        return;
    SetSignatureKills(Signature, min(max(1, Signature->NumSignatureChargesPerUse), Signature->AuthSignatureChargeAmount + 1));
    AresLog("[Dash] elimination %d/%d, charge=%d", Signature->AuthSignatureChargeAmount, Signature->NumSignatureChargesPerUse, Signature->AuthResourceAmount);
}

// Deux eliminations faites : le dash revient, tout de suite ou des que le premier est utilise.
static void TickSignatures()
{
    static uint64 Last = 0;
    if (GetTickCount64() - Last < 250 || AbilitiesAreFree())
        return;
    Last = GetTickCount64();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        USignatureAbilityResourceComponent* Signature = GetSignature(PC);
        if (!Signature || Signature->AuthSignatureChargeAmount < max(1, Signature->NumSignatureChargesPerUse) || Signature->AuthResourceAmount >= max(1, Signature->MaxCharges))
            continue;
        SetCharges(Signature, Signature->AuthResourceAmount + 1);
        SetSignatureKills(Signature, 0);
        AresLog("[Dash] rendu, charge=%d", Signature->AuthResourceAmount);
    }
}

// ---------------------------------------------------------------------------
// Equipement d'un joueur mort, ou d'un debut de mi-temps : Classic, sans bouclier.
// ---------------------------------------------------------------------------
static void StripLoadout(AShooterPlayerController* PC)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    UAresInventory* Inventory = Character->Inventory;
    UClass* Classic = GetSidearmClass();
    if (!Inventory || !Classic)
        return;

    auto Get = [&](EAresItemSlot Index) -> AAresItem* {
        UItemSlot* Slot = Inventory->ItemSlots[(uint8)Index];
        return Slot ? Slot->Contents : nullptr;
    };
    AAresItem* Primary = Get(EAresItemSlot::Primary);
    AAresItem* Old = Get(EAresItemSlot::Secondary);
    AAresEquippable* Side = Old ? Old->Cast<AAresEquippable>() : nullptr;
    if (!Old || Old->Class != Classic)
    {
        TSubclassOf<AAresEquippable> Class = Classic;
        if (AAresEquippable* Fresh = Inventory->AuthCreateAndAddEquippable(Class))
        {
            Fresh->MyPawn = Character;
            Fresh->AttributeOwner = Character;
            FillAmmo(Fresh);
            Replaced.push_back({ PC, Character, Old, Fresh, GetTickCount64(), 0 });
            Side = Fresh;
        }
    }
    if (AAresEquippable* Gun = Primary ? Primary->Cast<AAresEquippable>() : nullptr)
        if (RemoveFromSlots(Character, Gun))
            Replaced.push_back({ PC, Character, Gun, Side, GetTickCount64(), 0 });

    if (AAresItem* Armor = Get(EAresItemSlot::Armor))
    {
        UItemSlot* Slot = Inventory->ItemSlots[(uint8)EAresItemSlot::Armor];
        Slot->Contents = nullptr;
        Slot->OnRep_Contents();
        Inventory->OnRep_ItemSlots();
        Character->OnInventoryItemsChanged();
        Replaced.push_back({ PC, Character, Armor, Side, GetTickCount64(), 0 });
    }
    if (Character->GetShield() > 0.f)
        SetShield(Character, 0.f);
    AresLog("[Credits] equipement perdu: %s, %s", NameOf(Primary).c_str(), NameOf(Old).c_str());
}

// ---------------------------------------------------------------------------
// Gains de fin de manche
// ---------------------------------------------------------------------------
static void PayRound(AShooterGameState* GameState, EAresTeamRole Winner, bool bPlanted)
{
    for (EAresTeamRole Role : { EAresTeamRole::Attacker, EAresTeamRole::Defender })
    {
        int& Streak = LossStreak[TeamIndex(FindTeam(GameState, Role))];
        const bool bWon = Role == Winner;
        Streak = bWon ? 0 : Streak + 1;
        const int32 Amount = bWon ? kWinReward : LossReward(Streak);
        const bool bPlantBonus = bPlanted && Role == EAresTeamRole::Attacker;

        for (AShooterPlayerController* PC : GetPlayers())
        {
            if (GetPlayerRole(GameState, PC) != Role)
                continue;
            AddMoney(PC, Amount, bWon ? "victoire" : "defaite");
            if (bPlantBonus)
                AddMoney(PC, kPlantReward, "spike pose");
        }
        if (BotRole() == Role)
            for (int i = 0; i < 5; i++)
                AddBotMoney(i, Amount + (bPlantBonus ? kPlantReward : 0));
    }
}

// ---------------------------------------------------------------------------
// Changement de camp et nouvelle partie
// ---------------------------------------------------------------------------
static void MovePlayersToNewSide(AShooterGameState* GameState)
{
    for (AShooterPlayerController* PC : GetPlayers())
        SpawnPoints.erase(PC);
    for (AShooterPlayerController* PC : GetPlayers())
        if (AActor* Start = PickStart(PC, nullptr))
        {
            const FVector At = Start->K2_GetActorLocation();
            RememberSpawn(PC, FVector(At.X, At.Y, At.Z + 10.f), Start->K2_GetActorRotation().Yaw);
        }
    GameState->ForceNetUpdate();
}

// Rend vrai si la manche ouvre une mi-temps (tout le monde repart a 800).
static bool AdvanceMatch(AShooterGameState* GameState)
{
    static bool bFirst = true;
    auto SetRound = [&](int32 Round) { ((void (*)(AShooterGameState*, int32))(ImageBase + 0x1A1FF00))(GameState, Round); };

    if (bFirst)
    {
        bFirst = false;
        return true;
    }
    if (bMatchOver)
    {
        bMatchOver = false;
        AresLog("[Partie] nouvelle partie");
        bool bMoved = false;
        for (FAresTeamInfo& Info : GameState->TeamComponents)
        {
            Info.Wins = Info.Points = 0;
            const EAresTeamRole Role = TeamIndex(&Info) == 0 ? EAresTeamRole::Attacker : EAresTeamRole::Defender;
            bMoved |= Info.TeamRole != Role;
            Info.TeamRole = Role;
        }
        *(int32*)(__int64(&GameState->RoundResults) + 8) = 0; // vide, memoire gardee
        SetRound(0);
        ResetTallies();
        for (AShooterPlayerController* PC : GetPlayers())
            if (AShooterPlayerState* State = GetShooterState(PC))
                State->NumUltimatePoints = 0;
        if (bMoved)
            MovePlayersToNewSide(GameState);
        return true;
    }

    SetRound(GameState->RoundNumber + 1);
    if (GameState->RoundNumber != kHalfRounds)
        return false;
    AresLog("[Partie] mi-temps: changement de camp");
    for (FAresTeamInfo& Info : GameState->TeamComponents)
        Info.TeamRole = Info.TeamRole == EAresTeamRole::Attacker ? EAresTeamRole::Defender : EAresTeamRole::Attacker;
    MovePlayersToNewSide(GameState);
    return true;
}

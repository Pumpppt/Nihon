// Brimstone (nom de code Sarge), inclus par Abilities.inl, apres Killjoy.inl.
//
// Le jeu affiche les objets et leurs effets. Le GS valide les clics sur la carte, inflige les
// degats de la frappe orbitale, et complete ce que le jeu n'aurait pas cree. Le feu de la molotov
// passe par OnPatchBegin et TickZones, comme celui de Phoenix.

struct FSargeObject
{
    FKept Actor;
    char Kind = 0; // M fumee, B balise, O frappe orbitale, P balise en vol, Q molotov en vol
    FVector At;
    uint64 Born = 0, NextHit = 0;
    bool bChecked = false, bPlaced = false;
};
static std::vector<FSargeObject> SargeObjects;
static std::vector<FSovaEvent> SargeEvents;
struct FSargeLanding { char Kind; FVector At; uint64 Time; };
static std::vector<FSargeLanding> SargeLandings; // projectile disparu : son effet doit exister

struct FSargeStim { FActiveGameplayEffectHandle Handle; uint64 InSince = 0, LeftAt = 0; bool bOurs = false; };

struct FSarge
{
    uint64 ScanUntil = 0;
    FKept Click;
    uint64 ClickAt = 0, CheckAt = 0, CheckFrom = 0;
    int ClickStep = 0, Before = 0;
    bool bUltimate = false;
    std::vector<FVector> Places;
    FSargeStim Stim;
    std::unordered_map<UObject*, uint64> StuckSince;
    uint64 NextStuck = 0;
};
static std::unordered_map<AShooterPlayerController*, FSarge> Sarges;

static bool IsSarge(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Sarge") == 0; }

static void OnSargeState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!SargeEvents.empty() && SargeEvents.back().Item.Object == Ability && SargeEvents.back().State == Name && Now - SargeEvents.back().At < 60)
        return;
    if (SargeEvents.size() < 100)
        SargeEvents.push_back({ FKept(Ability), Name, Now });
}

static float SargeSmokeRadius(AActor* Smoke) // Bots.inl ; elle tombe pendant 2 s, puis dure 14 s
{
    for (const FSargeObject& Object : SargeObjects)
        if (Object.Actor.Object == Smoke)
        {
            const uint64 Age = GetTickCount64() - Object.Born;
            return Age < 2350 || Age > 16500 ? 0.f : 410.f;
        }
    return 410.f;
}

// --- Clics sur la carte ----------------------------------------------------------------------
static void OnSargeClick(UMapTargetingStateComponent* State, const FVector* Points, int Count) // Omen.inl
{
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Body = PC->CachedShooterCharacter;
        if (!OwnsItem(Body, State->Outer))
            continue;
        FSarge& Sarge = Sarges[PC];
        if (Sarge.ClickAt)
            return;
        const float* Range = ValueOf<float>(State, "MapTargetingRange");
        const float Limit = (Range && *Range > 500.f ? *Range : 4200.f) + 50.f;
        const FVector Here = Body->K2_GetActorLocation();
        Sarge.bUltimate = State->Outer->GetName().find("Ability_Sarge_X") == 0;
        Sarge.Before = ChargesBeforeClick;
        const int Most = Sarge.bUltimate ? 1 : max(1, min(3, Sarge.Before));
        Sarge.Places.clear();
        for (int i = 0; i < Count && i < 8 && (int)Sarge.Places.size() < Most; i++)
        {
            FVector At;
            const bool bValid = MapPlace(State, Points[i], &At) && Distance2D(At, Here) <= Limit;
            AresLog("[Brimstone] clic %d/%d (%.0f %.0f %.0f): valide=%d -> (%.0f %.0f %.0f), a %.0f", i + 1, Count, Points[i].X, Points[i].Y, Points[i].Z, (int)bValid, At.X, At.Y, At.Z, Distance2D(At, Here));
            if (bValid)
                Sarge.Places.push_back(At);
        }
        if (Sarge.Places.empty())
        {
            State->MulticastInvalidMapClick(Points[0]);
            return;
        }
        Sarge.Click = FKept(State);
        Sarge.ClickAt = GetTickCount64();
        Sarge.ClickStep = 0;
        return;
    }
}

static void TickSargeClick(AShooterPlayerController* PC, FSarge& Sarge)
{
    if (!Sarge.ClickAt)
        return;
    UMapTargetingStateComponent* Map = (UMapTargetingStateComponent*)Sarge.Click.Get();
    AAresEquippable* Item = Map && Map->Outer ? Map->Outer->Cast<AAresEquippable>() : nullptr;
    if (!Map || CurrentState(Item) != Map || IsPlayerDead(PC))
    {
        Sarge.ClickAt = 0;
        return;
    }
    const uint64 Age = GetTickCount64() - Sarge.ClickAt;
    if (Sarge.ClickStep == 0 && Age >= 30)
    {
        Sarge.ClickStep = 1;
        Map->SetOutputContext(UKismetMathLibrary::MakeTransform(Sarge.Places[0], FRotator(), FVector(1.f, 1.f, 1.f)));
        TArray<FVector> Places;
        for (const FVector& At : Sarge.Places)
            Places.Add(At);
        Map->MulticastRespondToValidMapClick(Places);
    }
    else if (Sarge.ClickStep == 1 && Age >= 350)
    {
        Sarge.ClickStep = 2;
        AresLog("[Brimstone] la carte n'enchaine pas: etat suivant force");
        Map->GoToNextState(0.f);
    }
    else if (Sarge.ClickStep == 2 && Age >= 1000)
    {
        Sarge.ClickAt = 0;
        AresLog("[Brimstone] ECHEC: toujours sur la carte");
    }
}

// --- Objets ----------------------------------------------------------------------------------
static void AddSargeObject(AActor* Actor, char Kind)
{
    for (const FSargeObject& Known : SargeObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FSargeObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.At = Actor->K2_GetActorLocation();
    Fresh.Born = GetTickCount64();
    if (!KilljoyOf(Actor)) // couleurs alliees, et equipe de la balise
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), Fresh.At);
    if (Kind == 'M' || Kind == 'B' || Kind == 'O')
    {
        Actor->bAlwaysRelevant = true;
        Actor->ForceNetUpdate();
    }
    for (auto& Pair : Sarges)
        Pair.second.ScanUntil = max(Pair.second.ScanUntil, Fresh.Born + 6000);
    AresLog("[Brimstone] %c %s en (%.0f %.0f %.0f), lanceur=%s", Kind, Actor->GetName().c_str(), Fresh.At.X, Fresh.At.Y, Fresh.At.Z, NameOf(Actor->Instigator).c_str());
    SargeObjects.push_back(Fresh);
}

static void FindSargeObjects()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 60;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [&](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("GameObject_Sarge_4_Smoke_") == 0 ? 'M' : Class.find("GameObject_Sarge_E_StimSatchel") == 0 ? 'B'
                : Class.find("GameObject_Sarge_X_OrbitalStrike") == 0 ? 'O' : Class.find("Projectile_Sarge_E_") == 0 ? 'P'
                : Class.find("Projectile_Sarge_Q_") == 0 ? 'Q' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddSargeObject(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
}

static const FSarge* SargeOf(AShooterCharacter* Character)
{
    for (const auto& Pair : Sarges)
        if (Pair.first->CachedShooterCharacter == Character)
            return &Pair.second;
    return nullptr;
}

// Le blueprint descend la frappe jusqu'au sol le plus bas de la zone. S'il se perd, on corrige.
static void KeepStrikeInPlace(FSargeObject& Object, AActor* Actor)
{
    const FSarge* Sarge = SargeOf(KilljoyOf(Actor));
    if (!Object.bPlaced && Sarge && Sarge->bUltimate && !Sarge->Places.empty())
    {
        Object.bPlaced = true;
        Object.At = FVector(Sarge->Places[0].X, Sarge->Places[0].Y, Sarge->Places[0].Z - 98.f);
    }
    const FVector Now = Actor->K2_GetActorLocation();
    if (IsSane(Now) && Distance2D(Now, Object.At) < 200.f && fabsf(Now.Z - Object.At.Z) < 1500.f)
        return;
    AresLog("[Brimstone] frappe perdue en (%.0f %.0f %.0f), remise en (%.0f %.0f %.0f)", Now.X, Now.Y, Now.Z, Object.At.X, Object.At.Y, Object.At.Z);
    Actor->K2_SetActorLocation(Object.At, false, nullptr, true);
    CallWith(Actor, "UpdatePosition", Object.At.Z);
    Actor->ForceNetUpdate();
}

static bool TickSargeObject(FSargeObject& Object) // faux : a oublier
{
    const uint64 Now = GetTickCount64(), Age = Now - Object.Born;
    AActor* Actor = Object.Actor.Actor();
    if (Object.Kind == 'P' || Object.Kind == 'Q')
    {
        if (Actor)
        {
            Object.At = Actor->K2_GetActorLocation();
            return true;
        }
        SargeLandings.push_back({ Object.Kind, Object.At, Now });
        return false;
    }
    if (!Actor)
        return false;
    const uint64 Life = Object.Kind == 'M' ? 19000 : Object.Kind == 'B' ? 15000 : 10500;
    if (Age > Life)
    {
        AresLog("[Brimstone] %c retire par le GS", Object.Kind);
        Actor->K2_DestroyActor();
        return false;
    }
    if (Object.Kind != 'O')
        return true;

    if (Age < 3000)
        KeepStrikeInPlace(Object, Actor);
    if (Age >= 2300 && !Object.bChecked)
    {
        Object.bChecked = true;
        UObject* Found = ReadIf(Actor, "damageCapsule");
        UPrimitiveComponent* Capsule = Found ? Found->Cast<UPrimitiveComponent>() : nullptr;
        const bool bFired = Capsule && Capsule->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
        AresLog("[Brimstone] rayon declenche par %s", bFired ? "le jeu" : "le GS");
        if (!bFired)
            CallSimple(Actor, "AuthFireLaser");
    }
    if (Age >= 2050 && Age < 5400 && Now >= Object.NextHit && ShotsCount())
    {
        Object.NextHit = Now + 155;
        const FVector At = Object.At;
        BurnZone(KilljoyOf(Actor), false, 20.f, 0.f, "Ability_Sarge_X", [&](const FVector& Body) { return Distance2D(Body, At) < 900.f; });
    }
    return true;
}

static void TickSargeObjects()
{
    for (size_t i = 0; i < SargeObjects.size();)
    {
        FSargeObject Object = SargeObjects[i]; // copie : un appel du jeu peut agrandir la liste
        if (TickSargeObject(Object))
            SargeObjects[i++] = Object;
        else
            SargeObjects.erase(SargeObjects.begin() + i);
    }
    for (size_t i = 0; i < SargeLandings.size();)
    {
        const FSargeLanding Landing = SargeLandings[i];
        if (GetTickCount64() - Landing.Time < 400)
        {
            ++i;
            continue;
        }
        SargeLandings.erase(SargeLandings.begin() + i);
        bool bThere = false;
        if (Landing.Kind == 'P')
            for (const FSargeObject& Object : SargeObjects)
                bThere |= Object.Kind == 'B' && Distance3D(Object.At, Landing.At) < 400.f;
        else
            for (const FFireZone& Fire : Fires)
                bThere |= Distance3D(Fire.At, Landing.At) < 400.f;
        AresLog("[Brimstone] %s en (%.0f %.0f %.0f), cree par %s", Landing.Kind == 'P' ? "balise" : "feu", Landing.At.X, Landing.At.Y, Landing.At.Z, bThere ? "le jeu" : "le GS");
        if (bThere)
            continue;
        FVector At = Landing.At, Floor;
        if (FindFloor(FVector(At.X, At.Y, At.Z + 10.f), nullptr, nullptr, Floor))
            At = FVector(Floor.X, Floor.Y, Floor.Z + 5.f);
        AActor* Actor = SpawnForSova(Landing.Kind == 'P' ? "GameObject_Sarge_E_StimSatchel_C" : "Patch_Sarge_Q_Molotov_NewMolotov_C", At, nullptr);
        if (Actor && Landing.Kind == 'P')
            AddSargeObject(Actor, 'B');
    }
}

// --- Balise stimulante -----------------------------------------------------------------------
static void EndStim(AShooterCharacter* Body, FSargeStim& Stim)
{
    if (Stim.bOurs && Body)
        Body->RemoveBuff(Stim.Handle);
    if (Stim.bOurs)
        AresLog("[Brimstone] stimulation finie");
    Stim = FSargeStim();
}

static void TickStim(AShooterPlayerController* PC, FSargeStim& Stim)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    AActor* Beacon = nullptr;
    if (!IsPlayerDead(PC))
        for (const FSargeObject& Object : SargeObjects)
            if (Object.Kind == 'B' && Now - Object.Born > 300 && Now - Object.Born < 12300 && Distance3D(Object.At, Body->K2_GetActorLocation()) < 600.f)
                Beacon = Object.Actor.Actor();
    if (!Beacon)
    {
        Stim.InSince = 0;
        if (Stim.bOurs && !Stim.LeftAt)
            Stim.LeftAt = Now;
        if (Stim.bOurs && (Now - Stim.LeftAt > 4000 || IsPlayerDead(PC))) // l'effet reste 4 s apres la sortie
            EndStim(Body, Stim);
        return;
    }
    Stim.LeftAt = 0;
    if (!Stim.InSince)
        Stim.InSince = Now;
    if (Stim.bOurs || Now - Stim.InSince < 500 || Now - Stim.InSince > 5000)
        return;
    auto It = StimmedAt.find(Body);
    if (It != StimmedAt.end() && Now - It->second < 14000) // le blueprint s'en est charge
    {
        Stim.InSince = Now - 6000;
        AresLog("[Brimstone] stimulation donnee par le jeu");
        return;
    }
    UClass* Buff = ClassNamed("Buff_Sarge_E_Stim_C");
    if (!Buff)
        return;
    Stim.Handle = Body->CreateAndApplyBuff(Buff, Beacon, Body, 1.f, false);
    Stim.bOurs = Stim.Handle.Handle >= 0;
    Stim.InSince = Now - 6000;
    AresLog("[Brimstone] stimulation donnee par le GS: poignee=%d", Stim.Handle.Handle);
}

// --- Joueur ----------------------------------------------------------------------------------
static void CheckSargeCast(AShooterPlayerController* PC, FSarge& Sarge) // apres la creation par le jeu
{
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    int Made = 0;
    for (const FVector& Place : Sarge.Places)
    {
        bool bThere = false;
        for (const FSargeObject& Object : SargeObjects)
            bThere |= Object.Kind == (Sarge.bUltimate ? 'O' : 'M') && Object.Born + 200 >= Sarge.CheckFrom && (Sarge.bUltimate || Distance2D(Object.At, Place) < 150.f);
        if (bThere)
            continue;
        ++Made;
        const char* Class = Sarge.bUltimate ? "GameObject_Sarge_X_OrbitalStrike_Production_C" : "GameObject_Sarge_4_Smoke_ProductionNEW_C";
        if (AActor* Actor = SpawnForSova(Class, FVector(Place.X, Place.Y, Place.Z + 20.f), nullptr))
        {
            Actor->Instigator = Body;
            AddSargeObject(Actor, Sarge.bUltimate ? 'O' : 'M');
        }
    }
    AresLog("[Brimstone] %s: %d demandee(s), dont %d creee(s) par le GS, charges avant=%d", Sarge.bUltimate ? "frappe" : "fumees", (int)Sarge.Places.size(), Made, Sarge.Before);
    if (Sarge.bUltimate || AbilitiesAreFree())
        return;
    UResourceComponent* Charges = ChargesOf(FindAbility(Body, "Ability_Sarge_4"));
    const int Left = max(0, Sarge.Before - (int)Sarge.Places.size());
    if (Charges && Charges->AuthResourceAmount != Left)
    {
        AresLog("[Brimstone] charges de fumee corrigees: %d -> %d", Charges->AuthResourceAmount, Left);
        SetCharges(Charges, Left);
    }
}

static bool SendToRest(AAresEquippable* Item, const char* Who)
{
    UEquippableStateMachineComponent* Machine = Item->EquippableStateMachine;
    UStateComponent* State = Machine ? Machine->GetCurrentState() : nullptr;
    UStateComponent* Rest = Machine ? Machine->GetInactiveState() : nullptr;
    if (!State || !Rest || State == Rest || !State->IsA(UScriptStateComponent::StaticClass()))
        return false;
    const std::string Before = State->GetName();
    ((UScriptStateComponent*)State)->GoToState(Rest, 0.f);
    AresLog("[Sorts] %s remis au repos (%s): %s -> %s", Item->GetName().c_str(), Who, Before.c_str(), NameOf(Machine->GetCurrentState()).c_str());
    return true;
}

static const char* const SargeParts[4] = { "Ability_Sarge_4", "Ability_Sarge_Q", "Ability_Sarge_E", "Ability_Sarge_X" };

// Un sort range mais pas revenu a son etat de repos ne pourrait plus etre utilise.
static void TickRest(AShooterCharacter* Body, const char* const (&Parts)[4], std::unordered_map<UObject*, uint64>& StuckSince, uint64& NextStuck)
{
    const uint64 Now = GetTickCount64();
    if (Now < NextStuck)
        return;
    NextStuck = Now + 400;
    for (const char* Part : Parts)
    {
        AAresEquippable* Item = FindAbility(Body, Part);
        UStateComponent* State = CurrentState(Item);
        UStateComponent* Rest = State ? Item->EquippableStateMachine->GetInactiveState() : nullptr;
        const bool bStuck = State && Rest && State != Rest && Body->Inventory->CurrentEquippable != Item && Body->Inventory->DesiredEquippable != Item && State->GetName().find("Cooldown") == std::string::npos;
        uint64& Since = StuckSince[Item];
        if (!bStuck)
            Since = 0;
        else if (!Since)
            Since = Now;
        else if (Now - Since > 2500)
        {
            Since = 0;
            SendToRest(Item, "serveur");
        }
    }
}

static void TickSarge()
{
    const std::vector<FSovaEvent> Events = std::move(SargeEvents);
    SargeEvents.clear();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (const FSovaEvent& Event : Events)
    {
        UObject* Found = Event.Item.Get();
        AAresEquippable* Item = Found ? Found->Cast<AAresEquippable>() : nullptr;
        for (AShooterPlayerController* PC : Players)
        {
            if (!Item || !OwnsItem(PC->CachedShooterCharacter, Item))
                continue;
            FSarge& Sarge = Sarges[PC];
            const std::string Name = Item->GetName();
            const bool bUltimate = Name.find("Ability_Sarge_X") == 0;
            static int Lines = 0;
            if (Lines++ < 250)
                AresLog("[Brimstone] %s -> %s", Name.c_str(), Event.State.c_str());
            if (Event.State != "InactiveState")
                Sarge.ScanUntil = max(Sarge.ScanUntil, Event.At + 8000);
            if ((Event.State == "SpawnSmokeManager" || Event.State == "SpawnAirStrike") && Sarge.bUltimate == bUltimate && !Sarge.Places.empty())
            {
                Sarge.CheckFrom = Event.At;
                Sarge.CheckAt = Event.At + 500;
            }
            if (bUltimate && Event.State == "ConsumeResourcesState")
                SpendKilljoyUltimate(PC);
        }
    }
    for (auto It = Sarges.begin(); It != Sarges.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Sarges.erase(It) : std::next(It);

    bool bScan = false;
    for (AShooterPlayerController* PC : Players)
        if (IsSarge(PC->CachedShooterCharacter))
            bScan |= GetTickCount64() < Sarges[PC].ScanUntil;
    if (bScan)
        FindSargeObjects();
    if (!SargeObjects.empty() || !SargeLandings.empty())
        TickSargeObjects();
    for (AShooterPlayerController* PC : Players)
    {
        if (!IsSarge(PC->CachedShooterCharacter))
            continue;
        FSarge& Sarge = Sarges[PC];
        TickSargeClick(PC, Sarge);
        if (Sarge.CheckAt && GetTickCount64() >= Sarge.CheckAt)
        {
            Sarge.CheckAt = 0;
            CheckSargeCast(PC, Sarge);
        }
        TickStim(PC, Sarge.Stim);
        if (!IsPlayerDead(PC))
            TickRest(PC->CachedShooterCharacter, SargeParts, Sarge.StuckSince, Sarge.NextStuck);
    }
}

static void ResetSarge(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FSargeObject> Old = std::move(SargeObjects);
    SargeObjects.clear();
    SargeEvents.clear();
    SargeLandings.clear();
    StimmedAt.clear();
    if (bNewRound)
    {
        for (const FSargeObject& Object : Old)
            if (AActor* Actor = Object.Actor.Actor())
                Actor->K2_DestroyActor();
        for (AShooterPlayerController* PC : GetPlayers())
        {
            auto It = Sarges.find(PC);
            if (It != Sarges.end() && IsSarge(PC->CachedShooterCharacter))
                EndStim(PC->CachedShooterCharacter, It->second.Stim);
        }
    }
    Sarges.clear();
}

// --- Client ----------------------------------------------------------------------------------
static void ClientSargeUnsafe()
{
    static uint64 Next = 0;
    const uint64 Now = GetTickCount64();
    UWorld* World = UWorld::GetWorld();
    if (Now < Next || !World || !World->GameState)
        return;
    Next = Now + 400;
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    AShooterPlayerController* Me = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    AShooterCharacter* Body = Me ? Me->CachedShooterCharacter : nullptr;
    static const char* const Breach[4] = { "Ability_Breach_4", "Ability_Breach_Q", "Ability_Breach_E", "Ability_Breach_X" };
    const bool bBreach = Body && Body->Class->GetName().find("Breach") == 0;
    if ((!IsSarge(Body) && !bBreach) || !Body->Inventory)
        return;
    static std::unordered_map<UObject*, int> Late;
    for (const char* Part : bBreach ? Breach : SargeParts)
    {
        AAresEquippable* Item = FindAbility(Body, Part);
        UEquippableStateMachineComponent* Machine = Item ? Item->EquippableStateMachine : nullptr;
        if (!Machine)
            continue;
        UObject* Mine = *(UObject**)(__int64(Machine) + 0x1A8); // etat predit
        UObject* Real = *(UObject**)(__int64(Machine) + 0x1B0); // etat du serveur
        UMapTargetingStateComponent* Map = Mine ? Mine->Cast<UMapTargetingStateComponent>() : nullptr;
        static int Lines = 0;
        static UObject* Screen = nullptr;
        if (Map && Map->MapInteractionWidget != Screen && Lines++ < 40) // une ligne par ouverture
        {
            Screen = Map->MapInteractionWidget;
            UResourceComponent* Charges = ChargesOf(Item);
            AresLog("[Brimstone] carte ouverte: %s, serveur=%s, ecran du bras=%s, ecran plein=%s, points possibles=%d", Mine->GetName().c_str(), NameOf(Real).c_str(), NameOf(Map->WorldWidgetComponent).c_str(),
                NameOf(Screen).c_str(), Charges ? Charges->GetMaxUnitsConsumable() : -1);
        }
        const bool bLate = Mine && Real && Mine != Real && Real->GetName() == "InactiveState" && Body->Inventory->CurrentEquippable != Item && Body->Inventory->DesiredEquippable != Item;
        Late[Item] = bLate ? Late[Item] + 1 : 0;
        if (Late[Item] >= 4)
        {
            Late[Item] = 0;
            SendToRest(Item, "client");
        }
    }
}

static void ClientSarge() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientSargeUnsafe))
    {
        bBroken = true;
        AresLog("[Brimstone] ERREUR : suivi des sorts coupe chez le client");
    }
}

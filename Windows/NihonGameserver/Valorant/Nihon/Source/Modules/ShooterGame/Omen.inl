// Omen (Wraith), inclus par Abilities.inl.
//
// Dans cet exe, la recherche de place, la teleportation et la reponse au clic sur la carte
// n'ont plus de partie serveur : le GS choisit l'arrivee et deplace le joueur lui-meme.

static uint64 OmenSmokeAt = 0; // derniere fumee creee

struct FOmen
{
    std::string StateE, StateX;
    FVector Aim, TargetE, TargetX, Start;
    bool bAim = false, bTargetE = false, bTargetX = false, bStart = false, bShade = false;
    float ShadeLife = 0.f;
    FKept Click;
    uint64 ClickAt = 0;
    int ClickStep = 0;
    uint64 ScanUntil = 0, RechargeAt = 0;
    int Charges = -1;
    float Charge = 0.f;
};
static std::unordered_map<AShooterPlayerController*, FOmen> Omens;

struct FOmenShot // projectile en vol
{
    FKept Actor;
    bool bSmoke = false, bStopped = false, bDone = false;
    UClass* Zone = nullptr;
    FVector Last;
    float Travelled = 0.f, Limit = 0.f;
    uint64 Born = 0, MovedAt = 0;
    int Hits = 0;
};
static std::vector<FOmenShot> OmenShots;

static UObject* ReadIf(UObject* Object, const char* Name) { return Object && FindProperty(Object, Name) ? ReadObject(Object, Name) : nullptr; }

static UStateComponent* CurrentState(AAresEquippable* Item)
{
    UStateMachineComponent* Machine = Item ? (UStateMachineComponent*)Item->EquippableStateMachine : nullptr;
    return Machine ? Machine->GetCurrentState() : nullptr;
}

static bool IsSane(const FVector& At) { return fabsf(At.X) < 1e5f && fabsf(At.Y) < 1e5f && fabsf(At.Z) < 1e5f; } // NaN compris

static float Distance3D(const FVector& A, const FVector& B)
{
    const float Flat = Distance2D(A, B);
    return sqrtf(Flat * Flat + (A.Z - B.Z) * (A.Z - B.Z));
}

// Un point d'arrivee ne doit jamais laisser les pieds dans le sol.
static FVector StandOn(const FVector& At, AActor* Ignored)
{
    FVector Floor;
    if (FindFloor(FVector(At.X, At.Y, At.Z + 20.f), Ignored, nullptr, Floor) && At.Z - Floor.Z < 98.f && At.Z - Floor.Z > -60.f)
        return FVector(At.X, At.Y, Floor.Z + 98.f);
    return At;
}

static FVector PlaceOf(const FTransform& Transform)
{
    FVector Location, Scale;
    FRotator Rotation;
    UKismetMathLibrary::BreakTransform(Transform, &Location, &Rotation, &Scale);
    return Location;
}

static bool ContextPlace(UStateComponent* State, FVector* Out)
{
    UScriptStateComponent* Script = State ? State->Cast<UScriptStateComponent>() : nullptr;
    UStateTransitionContext* Context = Script ? Script->GetCurrentContext() : nullptr;
    UTransformTransitionContext* Found = Context ? Context->Cast<UTransformTransitionContext>() : nullptr;
    if (!Found)
        return false;
    *Out = PlaceOf(Found->Transform);
    return IsSane(*Out) && (Out->X != 0.f || Out->Y != 0.f);
}

// Dernier recours pour le pas de l'ombre : le sol au bout du regard.
static bool AimPlace(AShooterPlayerController* PC, FVector* Out)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector Center = Character->K2_GetActorLocation(), Eye(Center.X, Center.Y, Center.Z + 64.f);
    const FRotator View = PC->GetControlRotation();
    const float Yaw = View.Yaw * 0.01745329f, Pitch = View.Pitch * 0.01745329f;
    const FVector Way(cosf(Yaw) * cosf(Pitch), sinf(Yaw) * cosf(Pitch), sinf(Pitch));
    for (float Range = 1500.f; Range >= 150.f; Range -= 50.f)
    {
        const FVector At(Eye.X + Way.X * Range, Eye.Y + Way.Y * Range, Eye.Z + Way.Z * Range);
        FVector Floor;
        if (!IsClear(Eye, At, Character, nullptr) || !FindFloor(At, Character, nullptr, Floor) || At.Z - Floor.Z > 750.f)
            continue;
        const FVector Stand(At.X, At.Y, Floor.Z + 98.f);
        if (!IsClear(FVector(Stand.X, Stand.Y, Stand.Z - 60.f), FVector(Stand.X, Stand.Y, Stand.Z + 90.f), Character, nullptr))
            continue;
        *Out = Stand;
        return true;
    }
    return false;
}

static void OmenTeleport(AShooterPlayerController* PC, const FVector& To, const char* Why)
{
    if (IsPlayerDead(PC) || GetGameState()->Phase != EAresGamePhase::InRound)
        return;
    const FVector At = StandOn(To, PC->CachedShooterCharacter);
    AresLog("[Omen] teleportation (%s) en (%.0f %.0f %.0f)", Why, At.X, At.Y, At.Z);
    StartTeleport(PC, At, FRotator(0.f, PC->GetControlRotation().Yaw, 0.f));
}

// --- Pas de l'ombre -------------------------------------------------------------------------
static void TickOmenStep(AShooterPlayerController* PC, FOmen& Omen)
{
    AAresEquippable* Item = FindAbility(PC->CachedShooterCharacter, "Ability_Wraith_E");
    UStateComponent* State = CurrentState(Item);
    const std::string Name = State ? State->GetName() : "";
    const FVector Here = PC->CachedShooterCharacter->K2_GetActorLocation();

    if (Name.find("PlacementTargeting") != std::string::npos)
    {
        const FVector At = PlaceOf(((UPlacementTargetingStateComponent*)State)->GetPlacementResult());
        if (IsSane(At) && (At.X != 0.f || At.Y != 0.f) && Distance3D(At, Here) < 2300.f)
        {
            Omen.Aim = At;
            Omen.bAim = true;
        }
    }
    if (Name == Omen.StateE)
        return;
    const std::string Before = Omen.StateE;
    Omen.StateE = Name;
    AresLog("[Omen] pas de l'ombre: %s -> %s", Before.c_str(), Name.c_str());
    if (Name == "StartTeleportAndCheckDestination")
    {
        FVector At;
        const char* From = "contexte";
        Omen.bTargetE = ContextPlace(State, &At) && Distance3D(At, Here) < 2300.f;
        if (!Omen.bTargetE && Omen.bAim)
        {
            From = "visee du jeu";
            At = Omen.Aim;
            Omen.bTargetE = true;
        }
        if (!Omen.bTargetE)
        {
            From = "regard";
            Omen.bTargetE = AimPlace(PC, &At);
        }
        Omen.TargetE = At;
        Omen.bAim = false;
        AresLog("[Omen] arrivee par %s: trouvee=%d (%.0f %.0f %.0f)", From, (int)Omen.bTargetE, At.X, At.Y, At.Z);
    }
    else if (Before == "StartTeleportAndCheckDestination" && Omen.bTargetE)
    {
        Omen.bTargetE = false;
        OmenTeleport(PC, Omen.TargetE, "pas de l'ombre");
    }
}

// --- Depuis les ombres ----------------------------------------------------------------------
static bool NearestGround(const FVector& Point, const FVector& Extent, FVector* Out)
{
    static UObject* System = (UObject*)UNavigationSystemV1::GetDefaultObj();
    static UFunction* Function = System ? System->Class->FindFunction("K2_ProjectPointToNavigation") : nullptr;
    if (!Function)
        return false;
    struct
    {
        UObject* World;
        FVector Point, Found;
        UObject* Data;
        UClass* Filter;
        FVector Extent;
        bool bResult;
    } Parms{ UWorld::GetWorld(), Point, FVector(), nullptr, nullptr, Extent, false };
    static_assert(sizeof(Parms) == 0x40, "K2_ProjectPointToNavigation");
    System->ProcessEvent(Function, &Parms);
    *Out = Parms.Found;
    return Parms.bResult;
}

// Chaque carte a sa propre version de cette fonction. Le SDK garde celle du premier appel et la
// donnerait aux autres cartes : le jeu s'arrete alors sur "Failed to find function".
static bool GameAcceptsPlace(UMapTargetingStateComponent* State, const FVector& Click, FVector* Out)
{
    UFunction* Function = State->Class->FindFunction("MapLocationIsValid");
    if (!Function)
        return false;
    struct
    {
        FVector Point, Found;
        bool bResult;
    } Parms{ Click, FVector(), false };
    static_assert(sizeof(Parms) == 0x1C, "MapLocationIsValid");
    State->ProcessEvent(Function, &Parms);
    *Out = Parms.Found;
    return Parms.bResult;
}

static bool MapPlace(UMapTargetingStateComponent* State, const FVector& Click, FVector* Out)
{
    if (GameAcceptsPlace(State, Click, Out) && IsSane(*Out) && (Out->X != 0.f || Out->Y != 0.f))
        return true;
    FVector Found;
    if (!NearestGround(FVector(Click.X, Click.Y, 500.f), FVector(120.f, 120.f, 2500.f), &Found))
        return false;
    *Out = FVector(Found.X, Found.Y, Found.Z + 98.f);
    return IsSane(*Out);
}

static void OnSargeClick(UMapTargetingStateComponent* State, const FVector* Points, int Count); // Sarge.inl
static UResourceComponent* ChargesOf(AAresEquippable* Item); // Cypher.inl
static int ChargesBeforeClick = 0; // le jeu en retire pendant le clic lui-meme
void BeforeMapClick(UObject* Object) // Launch.cpp, avant ServerValidateMapClick
{
    const bool bSarge = Object && Object->Outer && Object->Outer->GetName().find("Ability_Sarge_") == 0;
    AAresEquippable* Item = bSarge ? Object->Outer->Cast<AAresEquippable>() : nullptr;
    UResourceComponent* Charges = Item ? ChargesOf(Item) : nullptr;
    ChargesBeforeClick = Charges ? Charges->AuthResourceAmount : 0;
}

void OnMapClick(UObject* Object, const void* Params) // Launch.cpp, apres ServerValidateMapClick
{
    UMapTargetingStateComponent* State = Object ? Object->Cast<UMapTargetingStateComponent>() : nullptr;
    const FVector* Points = *(const FVector* const*)Params;
    const int Count = *(const int*)(__int64(Params) + 8);
    if (State && Points && Count > 0 && State->Outer && State->Outer->GetName().find("Ability_Sarge_") == 0)
    {
        OnSargeClick(State, Points, Count);
        return;
    }
    if (!State || !Points || Count < 1 || !State->Outer || State->Outer->GetName().find("Ability_Wraith_X") == std::string::npos)
        return;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!OwnsItem(PC->CachedShooterCharacter, State->Outer))
            continue;
        FOmen& Omen = Omens[PC];
        FVector At;
        const bool bValid = MapPlace(State, Points[0], &At);
        AresLog("[Omen] clic sur la carte (%.0f %.0f %.0f): valide=%d -> (%.0f %.0f %.0f)", Points[0].X, Points[0].Y, Points[0].Z, (int)bValid, At.X, At.Y, At.Z);
        if (!bValid)
        {
            State->MulticastInvalidMapClick(Points[0]);
            return;
        }
        Omen.TargetX = At;
        Omen.bTargetX = true;
        Omen.Click = FKept(State);
        Omen.ClickAt = GetTickCount64();
        Omen.ClickStep = 0;
        return;
    }
}

// L'etat qui depense l'ultime ne retire rien dans cet exe.
static void SpendOmenUltimate(AShooterPlayerController* PC)
{
    if (UResourceComponent* Resource = GetUltimate(PC))
        SetCharges(Resource, 0);
    UltimateUsed[PC] = false;
    if (AShooterPlayerState* State = GetShooterState(PC))
    {
        State->NumUltimatePoints = 0;
        State->ForceNetUpdate();
    }
    AresLog("[Ultime] depensee");
}

// L'ultime annule traverse tous ses etats de retour dans la meme image : la boucle plus bas
// ne les voit jamais. Cet appel vient du changement d'etat lui-meme.
static UObject* OmenReturning = nullptr;
void OnOmenReturn(UObject* Ability) // AresInventory.cpp
{
    if (Ability && Ability->GetName().find("Ability_Wraith_X") == 0)
        OmenReturning = Ability;
}

static void OmenGoBack(AShooterPlayerController* PC, FOmen& Omen, const char* Why)
{
    Omen.bShade = Omen.bTargetX = false;
    if (!Omen.bStart)
        return;
    Omen.bStart = false;
    UntouchableUntil[PC->CachedShooterCharacter] = GetTickCount64() + 1000; // le temps du retour
    OmenTeleport(PC, Omen.Start, Why);
}

// Pendant l'arrivee, Omen n'est qu'une ombre : les tirs ne le blessent pas, mais une ombre
// detruite le ramene d'ou il vient.
static bool IsShade(AShooterCharacter* Character)
{
    for (auto& Pair : Omens)
        if (Pair.second.bShade && Pair.first->CachedShooterCharacter == Character)
            return true;
    return false;
}

static void HurtShade(AShooterCharacter* Character, float Damage)
{
    for (auto& Pair : Omens)
        if (Pair.second.bShade && Pair.first->CachedShooterCharacter == Character)
        {
            Pair.second.ShadeLife -= Damage;
            AresLog("[Omen] ombre touchee: -%.0f, reste %.0f", Damage, Pair.second.ShadeLife);
        }
}

static void TickOmenUltimate(AShooterPlayerController* PC, FOmen& Omen)
{
    AAresEquippable* Item = FindAbility(PC->CachedShooterCharacter, "Ability_Wraith_X");
    UStateComponent* State = CurrentState(Item);
    const std::string Name = State ? State->GetName() : "";

    // Le clic est valide : si le jeu n'enchaine pas seul, on l'y pousse.
    UObject* Clicked = Omen.ClickAt ? Omen.Click.Get() : nullptr;
    if (Omen.ClickAt && (!Clicked || Clicked != State))
        Omen.ClickAt = 0;
    else if (Omen.ClickAt)
    {
        UMapTargetingStateComponent* Map = (UMapTargetingStateComponent*)Clicked;
        const uint64 Age = GetTickCount64() - Omen.ClickAt;
        if (Omen.ClickStep == 0 && Age >= 60)
        {
            Omen.ClickStep = 1;
            Map->SetOutputContext(UKismetMathLibrary::MakeTransform(Omen.TargetX, FRotator(), FVector(1.f, 1.f, 1.f)));
            TArray<FVector> Places;
            Places.Add(Omen.TargetX);
            Map->MulticastRespondToValidMapClick(Places);
        }
        else if (Omen.ClickStep == 1 && Age >= 350)
        {
            Omen.ClickStep = 2;
            AresLog("[Omen] la carte n'enchaine pas: etat suivant force");
            Map->GoToNextState(0.f);
        }
        else if (Omen.ClickStep == 2 && Age >= 1000)
        {
            Omen.ClickAt = 0;
            AresLog("[Omen] ECHEC: toujours dans %s", Name.c_str());
        }
    }

    if (OmenReturning && OmenReturning == Item)
    {
        OmenReturning = nullptr;
        OmenGoBack(PC, Omen, "ultime annule");
    }
    else if (Omen.bShade && Omen.ShadeLife <= 0.f)
    {
        OmenGoBack(PC, Omen, "ombre detruite");
        if (UScriptStateComponent* Script = State ? State->Cast<UScriptStateComponent>() : nullptr)
            Script->GoToNextState(0.f);
    }

    if (Name == Omen.StateX)
        return;
    const std::string Before = Omen.StateX;
    Omen.StateX = Name;
    AresLog("[Omen] ultime: %s -> %s", Before.c_str(), Name.c_str());
    if (Name == "DisappearAndEQS")
    {
        Omen.Start = PC->CachedShooterCharacter->K2_GetActorLocation();
        Omen.bStart = true;
        FVector At;
        if (!Omen.bTargetX && ContextPlace(State, &At))
        {
            Omen.TargetX = At;
            Omen.bTargetX = true;
        }
        SpendOmenUltimate(PC);
    }
    else if (Before == "DisappearAndEQS" && Omen.bTargetX)
    {
        Omen.bTargetX = false;
        Omen.bShade = Name == "ApplyBuffState_CancelPeriod";
        Omen.ShadeLife = 100.f;
        OmenTeleport(PC, Omen.TargetX, "ultime");
    }
    else if (Name == "UnequipState_TeleportComplete" || Name == "InactiveState")
    {
        if (!Omen.bStart)
            UltimateUsed[PC] = false; // carte refermee sans choisir : les points restent
        Omen.bStart = Omen.bTargetX = Omen.bShade = false;
    }
}

// --- Fumee et paranoia ----------------------------------------------------------------------
static void OmenSmokeZone(const FOmenShot& Shot)
{
    AShooterCharacter* Thrower = ThrowerOf("Zone_Wraith_4", Shot.Last);
    AActor* Zone = Shot.Zone ? SpawnActorUnfinished<AActor>(Shot.Zone, Shot.Last, FRotator(), Thrower) : nullptr;
    AresLog("[Omen] fumee posee par le GS en (%.0f %.0f %.0f): %d", Shot.Last.X, Shot.Last.Y, Shot.Last.Z, (int)(Zone != nullptr));
    if (!Zone)
        return;
    Zone->Instigator = Thrower;
    Zone->bAlwaysRelevant = true;
    FinishSpawnActor(Zone, Shot.Last, FRotator());
    Zone->SetReplicates(true);
    OmenSmokeAt = GetTickCount64();
}

static void FindOmenShots(const FOmen& Omen)
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 50;
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
    {
        const std::string Class = Projectile->Class->GetName();
        const bool bSmoke = Class.find("Projectile_Wraith_4") == 0;
        if ((!bSmoke && Class.find("Projectile_Wraith_Q") != 0) || Projectile->GetName().find("Default__") == 0 || Projectile->bActorIsBeingDestroyed)
            continue;
        bool bKnown = false;
        for (const FOmenShot& Shot : OmenShots)
            bKnown |= Shot.Actor.Object == Projectile && Shot.Actor.Index == Projectile->Index;
        if (bKnown)
            continue;
        FOmenShot Shot;
        Shot.Actor = FKept(Projectile);
        Shot.bSmoke = bSmoke;
        Shot.Last = Projectile->K2_GetActorLocation();
        Shot.Born = Shot.MovedAt = GetTickCount64();
        if (!Projectile->Instigator)
            Projectile->Instigator = ThrowerOf(Class, Shot.Last);
        if (bSmoke)
        {
            if (UObject* Zone = ReadIf(Projectile, "SpawnedSmoke"))
                Shot.Zone = (UClass*)Zone;
            UObject* Range = ReadIf(Projectile, "Comp_Projectile_Charged_Distance");
            const float* Limit = Range && FindProperty(Range, "ChargeDistance") ? ValueOf<float>(Range, "ChargeDistance") : nullptr;
            Shot.Limit = Limit && *Limit > 1.f ? *Limit : max(400.f, Omen.Charge * 8000.f);
        }
        AresLog("[Omen] projectile %s, portee=%.0f, charge=%.2f", Projectile->GetName().c_str(), Shot.Limit, Omen.Charge);
        OmenShots.push_back(Shot);
    }
}

static void TickOmenShots()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < OmenShots.size();)
    {
        FOmenShot& Shot = OmenShots[i];
        AActor* Actor = Shot.Actor.Actor();
        if (Shot.bDone) // garde tant qu'il existe, sinon il serait pris pour un nouveau
        {
            if (Actor)
                ++i;
            else
                OmenShots.erase(OmenShots.begin() + i);
            continue;
        }
        if (Actor)
        {
            const FVector At = Actor->K2_GetActorLocation();
            const float Moved = Distance3D(At, Shot.Last);
            if (Moved > 1.f)
                Shot.MovedAt = Now;
            Shot.Travelled += Moved;
            Shot.Last = At;
        }
        if (!Shot.bSmoke)
        {
            // Paranoia traverse les murs : seule la distance compte.
            for (FBot& Bot : Bots)
            {
                if (!Actor || !Bot.Pawn || Bot.bDead || Distance3D(Bot.Pawn->K2_GetActorLocation(), Shot.Last) > 480.f)
                    continue;
                if (Now >= Bot.BlindUntil)
                {
                    ++Shot.Hits;
                    AresLog("[Omen] paranoia: bot %d ne voit plus", Bot.Index);
                }
                Bot.BlindUntil = max(Bot.BlindUntil, Now + 2200);
                Bot.Target = nullptr;
            }
            if (!Actor || Now - Shot.Born > 6000)
            {
                AresLog("[Omen] paranoia finie: %.0f parcourus, %d bot(s)", Shot.Travelled, Shot.Hits);
                OmenShots.erase(OmenShots.begin() + i);
                continue;
            }
            ++i;
            continue;
        }
        const bool bZone = OmenSmokeAt >= Shot.Born;
        if (Actor && !Shot.bStopped && Shot.Travelled > Shot.Limit + 250.f)
        {
            Shot.bStopped = true;
            AresLog("[Omen] fumee arretee par le GS a %.0f", Shot.Travelled);
            ((AProjectile*)Actor)->StopProjectile();
        }
        // Le jeu pose la fumee une seconde apres l'arret.
        if (bZone || !Actor || Now - Shot.MovedAt > 1700 || Now - Shot.Born > 9000)
        {
            Shot.bDone = true;
            const FOmenShot Done = Shot;
            AresLog("[Omen] fumee: %.0f parcourus, posee par le jeu=%d", Done.Travelled, (int)bZone);
            if (!bZone && GetGameState()->Phase == EAresGamePhase::InRound)
            {
                OmenSmokeZone(Done);
                if (Actor)
                    Actor->K2_DestroyActor();
            }
            continue;
        }
        ++i;
    }
}

static void TickOmenSmoke(AShooterPlayerController* PC, FOmen& Omen)
{
    const uint64 Now = GetTickCount64();
    AAresEquippable* Smoke = FindAbility(PC->CachedShooterCharacter, "Ability_Wraith_4");
    AAresEquippable* Paranoia = FindAbility(PC->CachedShooterCharacter, "Ability_Wraith_Q");
    for (AAresEquippable* Item : { Smoke, Paranoia })
        if (UStateComponent* State = CurrentState(Item))
            if (State->GetName() != "InactiveState")
                Omen.ScanUntil = Now + 1500;
    if (UObject* Charged = ReadIf(Smoke, "Comp_Equippable_Charged"))
        if (FindProperty(Charged, "CurrentCharge") && Omen.ScanUntil > Now)
            if (const float* Value = ValueOf<float>(Charged, "CurrentCharge"))
                if (*Value > 0.1001f || Omen.ScanUntil == Now + 1500)
                    Omen.Charge = *Value;
    if (Now < Omen.ScanUntil)
        FindOmenShots(Omen);

    // Recharge de la fumee, si le minuteur du jeu ne la rend pas.
    UObject* Found = ReadIf(Smoke, "Comp_Ability_CooldownChargeComponent");
    UEquipmentChargeComponent* Charge = Found ? Found->Cast<UEquipmentChargeComponent>() : nullptr;
    if (!Charge)
        return;
    const int Max = max(1, Charge->MaxCharges), Have = Charge->AuthResourceAmount;
    if (Have != Omen.Charges || Have >= Max)
    {
        if (Have != Omen.Charges)
            AresLog("[Omen] fumees: %d/%d", Have, Max);
        Omen.Charges = Have;
        const float* Seconds = FindProperty(Charge, "CooldownSeconds") ? ValueOf<float>(Charge, "CooldownSeconds") : nullptr;
        Omen.RechargeAt = Now + (uint64)((Seconds && *Seconds > 1.f ? *Seconds : 35.f) * 1000.f) + 1500;
    }
    else if (Now >= Omen.RechargeAt && GetGameState()->Phase == EAresGamePhase::InRound)
    {
        SetCharges(Charge, Have + 1);
        AresLog("[Omen] fumee rendue par le GS");
    }
}

static void TickOmen()
{
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (PC->CachedShooterCharacter->Class->GetName().find("Wraith") != 0)
            continue;
        FOmen& Omen = Omens[PC];
        TickOmenStep(PC, Omen);
        TickOmenUltimate(PC, Omen);
        TickOmenSmoke(PC, Omen);
    }
    TickOmenShots();
}

static void ResetOmen()
{
    Omens.clear();
    OmenShots.clear();
    OmenReturning = nullptr;
}
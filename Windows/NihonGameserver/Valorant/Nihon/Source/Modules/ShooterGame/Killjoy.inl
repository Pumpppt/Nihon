// Killjoy, inclus par Abilities.inl, apres Viper.inl.
//
// Le jeu pose et affiche les objets, et joue leurs effets. Le GS fait ce que le serveur d'origine
// faisait : la tourelle vise et tire, le robot d'alarme poursuit, les nanoswarms blessent, et
// l'ultime immobilise les bots. Il complete aussi la pose, la reprise et la recharge.

struct FKilljoyObject
{
    FKept Actor;
    char Kind = 0; // E tourelle, Q robot d'alarme, N nanoswarm, Z nuage du nanoswarm, U ultime, W onde
    FVector At;
    uint64 Born = 0, MovedAt = 0, StepAt = 0;
    uint64 UsedAt = 0;  // repris par le joueur, ou declenche
    uint64 DeadAt = 0;  // detruit par un bot
    uint64 LostAt = 0, NextLook = 0, NextShot = 0, NextPath = 0;
    int Step = 0, Prey = -1, Shots = 0;
    float Life = 0.f, Yaw = 0.f, Base = 0.f, Pitch = 0.f;
    FEffectID Fire{}, Locked{};
    bool bFiring = false, bLocked = false, bDone = false;
    FVector Drive;
    std::vector<FVector> Path;
    size_t PathStep = 0;
};
static std::vector<FKilljoyObject> KilljoyObjects;
static std::vector<FSovaEvent> KilljoyEvents;

struct FKilljoy
{
    uint64 ScanUntil = 0, UseSeen = 0, RestAt = 0;
    uint64 PlaceAt[3] = {}, PlaceFrom[3] = {}; // pose a verifier : Q, E, X
    bool bKeys[2] = {};
    uint64 HeldSince[2] = {}, RecallAt[2] = {};
    uint64 BackAt[2] = {};                     // charge a rendre : Q, E
};
static std::unordered_map<AShooterPlayerController*, FKilljoy> Killjoys;

static bool IsKilljoy(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Killjoy") == 0; }
static const char* const KilljoyParts[3] = { "Ability_Killjoy_Q", "Ability_Killjoy_E_Turret_C", "Ability_Killjoy_X" };

static void OnKilljoyState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!KilljoyEvents.empty() && KilljoyEvents.back().Item.Object == Ability && KilljoyEvents.back().State == Name && Now - KilljoyEvents.back().At < 60)
        return;
    if (KilljoyEvents.size() < 100)
        KilljoyEvents.push_back({ FKept(Ability), Name, Now });
}

static UEffectManagerComponent* EffectsOf(AActor* Actor)
{
    UActorComponent* Component = Actor->GetComponentByClass(UEffectManagerComponent::StaticClass());
    return Component ? Component->Cast<UEffectManagerComponent>() : nullptr;
}

static AShooterCharacter* KilljoyOf(AActor* Actor)
{
    APawn* Pawn = Actor ? Actor->Instigator : nullptr;
    return Pawn ? Pawn->Cast<AShooterCharacter>() : nullptr;
}

static UResourceComponent* DeviceCharge(AShooterCharacter* Character, int k)
{
    UObject* Found = ReadIf(FindAbility(Character, KilljoyParts[k]), "Comp_Ability_CooldownChargeComponent");
    return Found ? Found->Cast<UResourceComponent>() : ChargesOf(FindAbility(Character, KilljoyParts[k]));
}

static FKilljoyObject* DeviceOf(AShooterCharacter* Character, char Kind)
{
    FKilljoyObject* Last = nullptr;
    for (FKilljoyObject& Object : KilljoyObjects)
        if (Object.Kind == Kind && !Object.DeadAt && Object.Actor.Actor() && KilljoyOf(Object.Actor.Actor()) == Character)
            Last = &Object;
    return Last;
}

static FBot* BotNumber(int Index)
{
    for (FBot& Bot : Bots)
        if (Bot.Index == Index && Bot.Pawn && !Bot.bDead)
            return &Bot;
    return nullptr;
}

static void ClearTimer(UObject* Object, const char* Name) // minuteur garde par un blueprint
{
    if (FindProperty(Object, Name))
        if (FTimerHandle* Handle = ValueOf<FTimerHandle>(Object, Name))
            UKismetSystemLibrary::K2_ClearAndInvalidateTimerHandle(Object, *Handle);
}

static void TakeControl(AShooterCharacter* Pawn) // coupe l'intelligence et la physique du jeu
{
    if (Pawn->Controller)
    {
        if (UObject* Brain = ReadIf(Pawn->Controller, "BrainComponent"))
            CallWith(Brain, "StopLogic", FString(L"Ares"));
        Pawn->Controller->SetActorTickEnabled(false);
    }
    if (UCharacterMovementComponent* Movement = Pawn->CharacterMovement)
    {
        Movement->SetMovementMode(EMovementMode::MOVE_None, 0);
        Movement->SetComponentTickEnabled(false);
    }
}

// --- Objets ----------------------------------------------------------------------------------
static void AddKilljoyObject(AActor* Actor, char Kind)
{
    for (const FKilljoyObject& Known : KilljoyObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FKilljoyObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.At = Fresh.Drive = Actor->K2_GetActorLocation();
    Fresh.Born = Fresh.MovedAt = Fresh.StepAt = GetTickCount64();
    Fresh.Yaw = Fresh.Base = Actor->K2_GetActorRotation().Yaw;
    Fresh.Life = Kind == 'E' ? 125.f : Kind == 'U' ? 150.f : 50.f;
    if (!KilljoyOf(Actor)) // les blueprints rendent la charge a l'Instigator
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), Fresh.At);
    Actor->bAlwaysRelevant = true;
    if (Kind == 'E' || Kind == 'Q')
    {
        AShooterCharacter* Pawn = (AShooterCharacter*)Actor;
        Pawn->ServerCosmeticDeathTimestamp = -1.f; // 0 : le client le croit mort, voir SpawnBot
        Actor->SetReplicates(true);
        Pawn->SetReplicateMovement(true);
        Actor->ForceNetUpdate();
    }
    if (Kind == 'U')
        for (auto& Pair : Killjoys)
            Pair.second.ScanUntil = max(Pair.second.ScanUntil, Fresh.Born + 17000);
    AresLog("[Killjoy] %c %s en (%.0f %.0f %.0f), angle=%.0f, lanceur=%s", Kind, Actor->GetName().c_str(), Fresh.At.X, Fresh.At.Y, Fresh.At.Z, Fresh.Yaw, NameOf(Actor->Instigator).c_str());
    KilljoyObjects.push_back(Fresh);
}

static void FindKilljoyObjects()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 80;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [&](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("Pawn_Killjoy_E_Turret") == 0 ? 'E' : Class.find("Pawn_Killjoy_Q_") == 0 ? 'Q'
                : Class.find("Projectile_Killjoy_4_RemoteBees") == 0 ? 'N' : Class.find("GameObject_Killjoy_4_BeeSwarm_Damage") == 0 ? 'Z'
                : Class.find("GameObject_Killjoy_X_Bomb") == 0 ? 'U' : Class.find("GameObject_Killjoy_X_Shockwave") == 0 ? 'W' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddKilljoyObject(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
    for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        Look(Character);
}

// Le personnage doit reposer au sol avant que le GS coupe sa physique.
static void SettleDevice(FKilljoyObject& Object, AShooterCharacter* Pawn)
{
    const float Half = Pawn->CapsuleComponent ? Pawn->CapsuleComponent->GetScaledCapsuleHalfHeight() : Object.Kind == 'E' ? 48.f : 30.f;
    const FVector At = Pawn->K2_GetActorLocation();
    FVector Floor;
    const bool bFloor = FindFloor(FVector(At.X, At.Y, At.Z - 60.f), Pawn, KilljoyOf(Pawn), Floor);
    const float Gap = bFloor ? At.Z - Half - Floor.Z : 0.f;
    Object.Drive = bFloor ? FVector(At.X, At.Y, Floor.Z + Half + 2.f) : At;
    if (fabsf(Gap) > 6.f)
        Pawn->K2_SetActorLocation(Object.Drive, false, nullptr, true);
    AresLog("[Killjoy] %c au sol en (%.0f %.0f %.0f), hauteur corrigee de %.0f, controleur=%s", Object.Kind, Object.Drive.X, Object.Drive.Y, Object.Drive.Z, Gap, NameOf(Pawn->Controller).c_str());
}

static void PlaceDevice(FKilljoyObject& Object, AShooterCharacter* Pawn, const FVector& Velocity)
{
    Pawn->K2_SetActorLocationAndRotation(Object.Drive, FRotator(0.f, Object.Yaw, 0.f), false, nullptr, true);
    Pawn->RemoteViewPitch = (uint16)(int)(Object.Pitch * 65536.f / 360.f);
    if (Pawn->Controller)
        Pawn->Controller->SetControlRotation(FRotator(Object.Pitch, Object.Yaw, 0.f));
    if (Pawn->CharacterMovement)
        Pawn->CharacterMovement->Velocity = Velocity;
    // Sinon le client peut lire sa position par rapport au sol ou il s'est pose.
    *(UObject**)(__int64(Pawn) + 0x428) = nullptr; // BasedMovement.MovementBase
    *(bool*)(__int64(Pawn) + 0x428 + 0x2C) = false;
    Pawn->ForceNetUpdate();
}

static void KillDevice(FKilljoyObject& Object, AActor* Actor)
{
    Object.DeadAt = GetTickCount64();
    if (UEffectManagerComponent* Manager = EffectsOf(Actor))
    {
        if (Object.bFiring)
            SendStop(Manager, &Object.Fire);
        if (Object.bLocked)
            SendStop(Manager, &Object.Locked);
    }
    Object.bFiring = Object.bLocked = false;
    RobotEffect((AShooterCharacter*)Actor, Object.Kind == 'E' ? "FXC_Killjoy_E_Turret_Destroyed_C" : Object.Kind == 'Q' ? "FXC_Killjoy_Q_Alarmbot_Destroyed_C" : "FXC_Killjoy_X_Destroyed_C", nullptr);
    if (Object.Kind != 'U')
    {
        const uint8 bRecalled = 0;
        CallWith(Actor, "ReplenishCharge", bRecalled);
    }
    if (Object.Kind == 'E')
        for (auto& Pair : Killjoys)
            if (Pair.first->CachedShooterCharacter == KilljoyOf(Actor))
                Pair.second.BackAt[1] = Object.DeadAt + 46500;
    AresLog("[Killjoy] %c detruit par un bot", Object.Kind);
}

static void HurtDevice(FKilljoyObject& Object, float Damage)
{
    AActor* Actor = Object.Actor.Actor();
    if (!Actor || Object.DeadAt)
        return;
    Object.Life = max(0.f, Object.Life - Damage);
    if (Object.Life <= 0.f)
    {
        KillDevice(Object, Actor);
        return;
    }
    if (Object.Kind == 'U')
        return;
    if (UDamageSectionComponent* Section = GetSection((AShooterCharacter*)Actor, EDamageSectionType::Health))
        SetLife(Section, Object.Life);
    if (Object.Kind == 'E')
        RobotEffect((AShooterCharacter*)Actor, "FXC_Killjoy_Turret_HitReact_C", nullptr);
    Actor->ForceNetUpdate();
}

static bool ShootDevice(FBot& Bot, const FVector& Eye, float DeltaTime) // Bots.inl, TickBot
{
    if (KilljoyObjects.empty())
        return false;
    const uint64 Now = GetTickCount64();
    FKilljoyObject* Best = nullptr;
    float Nearest = 2500.f;
    FVector Aim;
    for (FKilljoyObject& Object : KilljoyObjects)
    {
        const bool bSeen = Object.Kind == 'E' || Object.Kind == 'U' || (Object.Kind == 'Q' && Object.Step == 2); // cache, le robot est invisible
        AActor* Actor = bSeen && !Object.DeadAt && !Object.UsedAt && !Object.bDone ? Object.Actor.Actor() : nullptr;
        if (!Actor)
            continue;
        const FVector At(Object.Drive.X, Object.Drive.Y, Object.Drive.Z + (Object.Kind == 'Q' ? 0.f : 25.f));
        const float Distance = Distance2D(Eye, At);
        if (Distance >= Nearest)
            continue;
        if (fabsf(TurnTo(0.f, YawTo(Eye, At) - Bot.Yaw, 180.f)) > 70.f && Now >= Bot.AlertUntil && Distance > 300.f)
            continue;
        if (!IsClear(Eye, At, Bot.Pawn, Actor) || IsBehindSmoke(Eye, At))
            continue;
        Best = &Object;
        Nearest = Distance;
        Aim = At;
    }
    if (!Best || Now < Bot.BlindUntil)
        return false;
    const float Wanted = YawTo(Eye, Aim);
    Bot.Yaw = TurnTo(Bot.Yaw, Wanted, 300.f * DeltaTime);
    if (Bot.ReloadUntil || Now < Bot.NextShot || fabsf(TurnTo(0.f, Wanted - Bot.Yaw, 180.f)) > 10.f)
        return true;
    if (Bot.Ammo <= 0)
    {
        Reload(Bot);
        return true;
    }
    StartFire(Bot);
    --Bot.Ammo;
    Bot.NextShot = Now + Bot.Gun->Interval + (Bot.Gun->Interval < 200 ? 60 : 250);
    if (Random(0.f, 1.f) < 0.4f)
        HurtDevice(*Best, floorf(GunDamage(*Bot.Gun, Nearest)));
    return true;
}

// --- Tourelle --------------------------------------------------------------------------------
static float TurretDamage(float Distance) // courbe du projectile : 8 au contact, 6 a 20 m, 4 a 40 m
{
    return max(4.f, 8.f - Distance / 1000.f);
}

static bool TurretSees(const FKilljoyObject& Object, AActor* Turret, const FVector& Eye, FBot& Bot)
{
    if (!Bot.Pawn || Bot.bDead)
        return false;
    const FVector Body = Bot.Pawn->K2_GetActorLocation();
    if (Distance2D(Eye, Body) > 10000.f || fabsf(TurnTo(0.f, YawTo(Eye, Body) - Object.Base, 180.f)) > 90.f)
        return false;
    if (!IsClear(Eye, Body, Turret, Bot.Pawn) && !IsClear(Eye, FVector(Body.X, Body.Y, Body.Z + 60.f), Turret, Bot.Pawn))
        return false;
    return !IsBehindSmoke(Eye, Body);
}

static void EndTurretFire(FKilljoyObject& Object, AShooterCharacter* Turret)
{
    if (Object.bFiring)
        if (UEffectManagerComponent* Manager = EffectsOf(Turret))
            SendStop(Manager, &Object.Fire);
    Object.bFiring = false;
}

static void TurretMood(FKilljoyObject& Object, AShooterCharacter* Turret, int Step) // 1 cherche, 2 vise, 3 tire, 4 pause
{
    if (Step != 3)
        EndTurretFire(Object, Turret);
    if (Step == 1 && Object.bLocked)
    {
        if (UEffectManagerComponent* Manager = EffectsOf(Turret))
            SendStop(Manager, &Object.Locked);
        Object.bLocked = false;
    }
    if (Step == 1)
        RobotEffect(Turret, "FXC_Killjoy_E_Turret_Searching_C", nullptr);
    if (Step == 2)
    {
        RobotEffect(Turret, "FXC_Killjoy_E_Turret_Alerted_C", nullptr);
        if (!Object.bLocked)
            RobotEffect(Turret, "FXC_Killjoy_E_Turret_HasTarget_C", &Object.Locked);
        Object.bLocked = true;
    }
    Object.Step = Step;
    Object.StepAt = GetTickCount64();
    Object.Shots = 0;
}

static void TurretShot(FKilljoyObject& Object, AShooterCharacter* Turret, const FVector& Eye, FBot& Bot)
{
    if (!Object.bFiring)
    {
        UClass* Effect = ClassNamed("FXC_Killjoy_E_TurretFire_C");
        Object.bFiring = Effect && SendFire(Turret, Effect, &Object.Fire);
        static int Lines = 0;
        if (Lines++ < 6)
            AresLog("[Killjoy] tourelle: tir, arme=%s, effet=%d", Turret->Inventory ? NameOf(Turret->Inventory->CurrentEquippable).c_str() : "None", (int)Object.bFiring);
    }
    const FVector Body = Bot.Pawn->K2_GetActorLocation();
    const float Distance = max(1.f, Distance3D(Eye, Body));
    AShooterCharacter* Owner = KilljoyOf(Turret);
    HitBot(Bot, PlayerOf(Owner), Owner ? FindAbility(Owner, "Ability_Killjoy_E_Turret_C") : nullptr, floorf(TurretDamage(Distance)), false, Body, FVector((Body.X - Eye.X) / Distance, (Body.Y - Eye.Y) / Distance, (Body.Z - Eye.Z) / Distance));
    if (!Bot.bDead && !Bot.Target) // il cherche d'ou ca vient
    {
        Bot.LastSeen = Object.Drive;
        Bot.AlertUntil = GetTickCount64() + 5000;
        Bot.bSearching = true;
    }
}

static void TickTurret(FKilljoyObject& Object, AShooterCharacter* Turret, float DeltaTime)
{
    const uint64 Now = GetTickCount64();
    if (Object.Step == 0)
    {
        if (Now - Object.Born < 2700) // elle se deplie
            return;
        SettleDevice(Object, Turret);
        TakeControl(Turret);
        if (Turret->Inventory && !Turret->Inventory->CurrentEquippable) // l'effet de tir lit l'arme
        {
            FBot Holder;
            Holder.Pawn = Turret;
            EquipBot(Holder, ClassNamed("Ability_Killjoy_E_TurretAttack_C"));
        }
        AresLog("[Killjoy] tourelle prete, angle=%.0f, arme=%s", Object.Base, Turret->Inventory ? NameOf(Turret->Inventory->CurrentEquippable).c_str() : "None");
        TurretMood(Object, Turret, 1);
        return;
    }

    const FVector Eye(Object.Drive.X, Object.Drive.Y, Object.Drive.Z + 32.f);
    const bool bActive = ShotsCount();
    FBot* Prey = bActive ? BotNumber(Object.Prey) : nullptr;
    if (Prey && Now >= Object.NextLook)
    {
        Object.NextLook = Now + 60;
        if (TurretSees(Object, Turret, Eye, *Prey))
            Object.LostAt = 0;
        else if (!Object.LostAt)
            Object.LostAt = Now;
    }
    if (Object.Prey >= 0 && (!Prey || (Object.LostAt && Now - Object.LostAt > 500)))
    {
        AresLog("[Killjoy] tourelle: perd le bot %d", Object.Prey);
        Object.Prey = -1;
        Object.LostAt = 0;
        Prey = nullptr;
        TurretMood(Object, Turret, 1);
    }
    if (!Prey && bActive && Now >= Object.NextLook)
    {
        Object.NextLook = Now + 100;
        float Nearest = 1e9f;
        for (FBot& Bot : Bots)
        {
            const float Distance = Bot.Pawn && !Bot.bDead ? Distance2D(Eye, Bot.Pawn->K2_GetActorLocation()) : 1e9f;
            if (Distance < Nearest && TurretSees(Object, Turret, Eye, Bot))
            {
                Nearest = Distance;
                Prey = &Bot;
            }
        }
        if (Prey)
        {
            Object.Prey = Prey->Index;
            AresLog("[Killjoy] tourelle: voit le bot %d a %.0f", Prey->Index, Nearest);
            TurretMood(Object, Turret, 2);
        }
    }

    float Wanted = Object.Base + 35.f * sinf((Now - Object.Born) / 1500.f), Rise = 0.f; // balaie la zone
    if (Prey)
    {
        const FVector Body = Prey->Pawn->K2_GetActorLocation();
        Wanted = YawTo(Eye, Body);
        Rise = atan2f(Body.Z + 10.f - Eye.Z, max(1.f, Distance2D(Eye, Body))) * 57.29578f;
    }
    Object.Yaw = TurnTo(Object.Yaw, Wanted, (Prey ? 300.f : 60.f) * DeltaTime);
    Object.Pitch += max(-120.f * DeltaTime, min(120.f * DeltaTime, Rise - Object.Pitch));

    const bool bAimed = Prey && !Object.LostAt && fabsf(TurnTo(0.f, Wanted - Object.Yaw, 180.f)) < 12.f;
    if (Object.Step == 2 && bAimed && Now - Object.StepAt >= 750)
        TurretMood(Object, Turret, 3);
    else if (Object.Step == 4 && bAimed && Now - Object.StepAt >= 1000)
        TurretMood(Object, Turret, 3);
    if (Object.Step == 3)
    {
        if (Object.Shots < 3 && Now >= Object.NextShot && bAimed)
        {
            ++Object.Shots;
            Object.NextShot = Now + 125;
            TurretShot(Object, Turret, Eye, *Prey);
        }
        else if (Object.Shots >= 3 ? Now >= Object.NextShot : Now - Object.StepAt > 900)
            TurretMood(Object, Turret, 4);
    }
    PlaceDevice(Object, Turret, FVector(0.f, 0.f, 0.f));
}

// --- Robot d'alarme --------------------------------------------------------------------------
static bool AlarmSees(AActor* Robot, const FVector& Eye, FBot& Bot, float Range)
{
    if (!Bot.Pawn || Bot.bDead)
        return false;
    const FVector Body = Bot.Pawn->K2_GetActorLocation();
    return Distance3D(Eye, Body) < Range && IsClear(Eye, Body, Robot, Bot.Pawn);
}

static void AlarmBlast(FKilljoyObject& Object, AActor* Robot)
{
    Object.bDone = true;
    int Hits = 0;
    const FVector From(Object.Drive.X, Object.Drive.Y, Object.Drive.Z + 40.f);
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead || Distance3D(From, Bot.Pawn->K2_GetActorLocation()) > 650.f || !BlastReaches(From, Bot.Pawn->K2_GetActorLocation(), Bot.Pawn, Robot))
            continue;
        ++Hits;
        Bot.VulnerableUntil = GetTickCount64() + 4000;
        Reveal(Bot, "FXC_Killjoy_Q_FragileDebuff_C", 4.f, "robot d'alarme");
    }
    AresLog("[Killjoy] robot d'alarme: explosion, %d bot(s) fragile(s) 4 s", Hits);
}

static void ChaseWith(FKilljoyObject& Object, AShooterCharacter* Robot, const FVector& Body, float DeltaTime)
{
    const uint64 Now = GetTickCount64();
    const float Half = 30.f, Speed = 750.f;
    FVector Feet(Object.Drive.X, Object.Drive.Y, Object.Drive.Z - Half - 2.f);
    if (Now >= Object.NextPath)
    {
        Object.NextPath = Now + 300;
        Object.PathStep = 0;
        if (!FindPath(Feet, FVector(Body.X, Body.Y, Body.Z - 88.f), Robot, Object.Path))
            Object.Path = { FVector(Body.X, Body.Y, Body.Z - 88.f) };
    }
    while (Object.PathStep < Object.Path.size() && Distance2D(Object.Path[Object.PathStep], Feet) < 30.f)
        ++Object.PathStep;
    FVector Velocity(0.f, 0.f, 0.f);
    if (Object.PathStep < Object.Path.size())
    {
        const FVector Next = Object.Path[Object.PathStep];
        const float Distance = max(1.f, Distance2D(Next, Feet)), Length = min(Distance, Speed * DeltaTime);
        const float X = (Next.X - Feet.X) / Distance, Y = (Next.Y - Feet.Y) / Distance;
        FVector Floor;
        const FVector Low(Feet.X, Feet.Y, Feet.Z + 40.f);
        if (IsClear(Low, FVector(Low.X + X * (Length + 25.f), Low.Y + Y * (Length + 25.f), Low.Z), Robot, KilljoyOf(Robot))
            && FindFloor(FVector(Feet.X + X * Length, Feet.Y + Y * Length, Feet.Z - 40.f), Robot, KilljoyOf(Robot), Floor))
        {
            Feet = FVector(Feet.X + X * Length, Feet.Y + Y * Length, max(Floor.Z, Feet.Z - 900.f * DeltaTime));
            Velocity = FVector(X * Speed, Y * Speed, 0.f);
        }
    }
    Object.Yaw = TurnTo(Object.Yaw, YawTo(Feet, Body), 540.f * DeltaTime);
    Object.Drive = FVector(Feet.X, Feet.Y, Feet.Z + Half + 2.f);
    PlaceDevice(Object, Robot, Velocity);
}

static void TickAlarmbot(FKilljoyObject& Object, AShooterCharacter* Robot, float DeltaTime)
{
    const uint64 Now = GetTickCount64();
    const FVector Eye(Object.Drive.X, Object.Drive.Y, Object.Drive.Z + 40.f);
    if (Object.Step == 0) // il se cache : 0,2 s puis 1,5 s
    {
        if (Now - Object.StepAt < 2100)
            return;
        SettleDevice(Object, Robot);
        ClearTimer(Robot, "BlackboardTimer"); // il relisait la cible du jeu et annulait l'alerte
        if (!IsSet(Robot, "IsBurrowed"))
        {
            AresLog("[Killjoy] robot d'alarme: cache par le GS");
            CallSimple(Robot, "Event Burrowed");
        }
        TakeControl(Robot);
        PlaceDevice(Object, Robot, FVector(0.f, 0.f, 0.f));
        Object.Step = 1;
        Object.StepAt = Now;
        AresLog("[Killjoy] robot d'alarme cache, pret");
        return;
    }
    if (Object.Step == 1)
    {
        if (Now < Object.NextLook || GetGameState()->Phase != EAresGamePhase::InRound)
            return;
        Object.NextLook = Now + 100;
        FBot* Prey = nullptr;
        for (FBot& Bot : Bots)
            if (AlarmSees(Robot, Eye, Bot, 550.f) && (!Prey || Distance2D(Eye, Bot.Pawn->K2_GetActorLocation()) < Distance2D(Eye, Prey->Pawn->K2_GetActorLocation())))
                Prey = &Bot;
        if (!Prey)
            return;
        AresLog("[Killjoy] robot d'alarme: detecte le bot %d", Prey->Index);
        CallSimple(Robot, "Event Detected");
        ClearTimer(Robot, "EnemySearchTimer");
        Object.Prey = Prey->Index;
        Object.Step = 2;
        Object.StepAt = Now;
        Object.LostAt = 0;
        return;
    }
    if (Object.Step == 2)
    {
        FBot* Prey = GetGameState()->Phase == EAresGamePhase::InRound ? BotNumber(Object.Prey) : nullptr;
        const bool bSees = Prey && AlarmSees(Robot, Eye, *Prey, 2000.f);
        if (bSees)
            Object.LostAt = 0;
        else if (!Object.LostAt)
            Object.LostAt = Now;
        if (!Prey || (Object.LostAt && Now - Object.LostAt > 3000)) // il se recache sur place
        {
            AresLog("[Killjoy] robot d'alarme: perd le bot %d", Object.Prey);
            CallSimple(Robot, "Event Detection Dropped");
            PlaceDevice(Object, Robot, FVector(0.f, 0.f, 0.f));
            Object.Prey = -1;
            Object.Step = 0;
            Object.StepAt = Now;
            return;
        }
        const FVector Body = Prey->Pawn->K2_GetActorLocation();
        if (Now - Object.StepAt < 300) // sort de sa cachette
            return;
        if (bSees && Distance3D(Object.Drive, Body) < 250.f)
        {
            Object.Step = 3;
            Object.StepAt = Now;
            PlaceDevice(Object, Robot, FVector(0.f, 0.f, 0.f));
            CallSimple(Robot, "Event Start Explosion"); // bond, puis explosion apres 0,65 s
            AresLog("[Killjoy] robot d'alarme: va exploser");
            return;
        }
        ChaseWith(Object, Robot, Body, DeltaTime);
        return;
    }
    if (!Object.bDone && Now - Object.StepAt >= 650)
        AlarmBlast(Object, Robot);
    if (Now - Object.StepAt > 950)
    {
        CallSimple(Robot, "Event Finish Explosion");
        if (!Robot->bActorIsBeingDestroyed)
            Robot->K2_DestroyActor();
        AresLog("[Killjoy] robot d'alarme: explosion finie par le GS");
    }
}

// --- Ultime ----------------------------------------------------------------------------------
// Un bot immobilise range son arme : mains vides pendant 8 s, puis il la reprend.
static void StowGun(FBot& Bot)
{
    UAresInventory* Inventory = Bot.Pawn->Inventory;
    if (!Inventory || !Inventory->CurrentEquippable || Bot.StowedGun)
        return;
    AAresEquippable* Gun = Inventory->CurrentEquippable;
    UItemSlot* Slot = Inventory->ItemSlots[(uint8)EAresItemSlot::Unarmed];
    AAresEquippable* Hands = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
    if (Hands)
        HoldItem(Bot.Pawn, Hands);
    else if (UClass* Class = ClassNamed("Equippable_Unarmed_C"))
        EquipBot(Bot, Class);
    Bot.StowedGun = Gun;
    Gun->SetActorHiddenInGame(true);
    Gun->ForceNetUpdate();
    AresLog("[Killjoy] bot %d range %s, en main: %s", Bot.Index, Gun->GetName().c_str(), NameOf(Inventory->CurrentEquippable).c_str());
}

static void TickStowedGuns()
{
    for (FBot& Bot : Bots)
    {
        if (!Bot.StowedGun)
            continue;
        AAresEquippable* Gun = Bot.StowedGun;
        if (!Bot.Pawn || Bot.bDead || !Bot.Pawn->Inventory)
        {
            Bot.StowedGun = nullptr;
            continue;
        }
        if (GetTickCount64() < Bot.DetainedUntil)
        {
            if (!Gun->bHidden) // la fin d'un desamorcage la remontre
            {
                Gun->SetActorHiddenInGame(true);
                Gun->ForceNetUpdate();
            }
            continue;
        }
        Bot.StowedGun = nullptr;
        Gun->SetActorHiddenInGame(false);
        Gun->ForceNetUpdate();
        if (Bot.Pawn->Inventory->CurrentEquippable != Gun)
            HoldItem(Bot.Pawn, Gun);
        AresLog("[Killjoy] bot %d reprend %s", Bot.Index, NameOf(Bot.Pawn->Inventory->CurrentEquippable).c_str());
    }
}

static void DetainBots(const FVector& At)
{
    if (!ShotsCount())
        return;
    int Hits = 0;
    const uint64 Now = GetTickCount64();
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead || Distance3D(At, Bot.Pawn->K2_GetActorLocation()) > 3250.f)
            continue;
        ++Hits;
        Bot.DetainedUntil = Now + 8000;
        Bot.Target = nullptr;
        StopFire(Bot);
        if (Defuse.Start && Defuse.Character == Bot.Pawn)
            CancelUse(Defuse, "desamorcage", "immobilise");
        if (BotPlant.Start && BotPlant.Character == Bot.Pawn)
            CancelUse(BotPlant, "pose du bot", "immobilise");
        StowGun(Bot);
        Reveal(Bot, "FXC_Killjoy_X_ShockwaveFinalDebuff_C", 8.f, "ultime de Killjoy");
    }
    AresLog("[Killjoy] ultime: %d bot(s) immobilise(s) 8 s", Hits);
}

static void SpendKilljoyUltimate(AShooterPlayerController* PC)
{
    UResourceComponent* Charge = GetUltimate(PC);
    AShooterPlayerState* State = GetShooterState(PC);
    if (AbilitiesAreFree() || !Charge || !State)
        return;
    SetCharges(Charge, 0);
    State->NumUltimatePoints = 0;
    State->ForceNetUpdate();
    UltimateUsed[PC] = false; // les points gagnes ensuite dans la manche comptent
    AresLog("[Ultime] depensee");
}

// --- Boucle des objets -----------------------------------------------------------------------
static bool HasWave(uint64 Since)
{
    for (const FKilljoyObject& Object : KilljoyObjects)
        if (Object.Kind == 'W' && Object.Born >= Since)
            return true;
    return false;
}

static bool TickKilljoyObject(FKilljoyObject& Object, float DeltaTime) // faux : a oublier
{
    const uint64 Now = GetTickCount64(), Age = Now - Object.Born;
    AActor* Actor = Object.Actor.Actor();
    if (!Actor)
    {
        if (Object.Kind == 'Q' && Object.Step == 3 && !Object.bDone) // le jeu l'a fait exploser juste avant
            AlarmBlast(Object, nullptr);
        return false;
    }
    if (Object.DeadAt)
    {
        if (Now - Object.DeadAt < (Object.Kind == 'U' ? 1500ull : 200ull))
            return true;
        Actor->K2_DestroyActor();
        return false;
    }
    if ((Object.Kind == 'E' || Object.Kind == 'Q') && Object.UsedAt && Now - Object.UsedAt > 2500) // repris, mais toujours la
    {
        AresLog("[Killjoy] %c retire par le GS", Object.Kind);
        Actor->K2_DestroyActor();
        return false;
    }
    switch (Object.Kind)
    {
    case 'E':
        if (Object.UsedAt || IsRunning(Actor)) // en cours de reprise
        {
            if (Object.Step)
                TurretMood(Object, (AShooterCharacter*)Actor, 1);
            Object.Step = 0;
            Object.Born = Now;
            Object.UsedAt = Object.UsedAt ? Object.UsedAt : Now;
        }
        else
            TickTurret(Object, (AShooterCharacter*)Actor, DeltaTime);
        return true;
    case 'Q':
        if (!Object.UsedAt)
            TickAlarmbot(Object, (AShooterCharacter*)Actor, DeltaTime);
        return true;
    case 'N':
    {
        const FVector At = Actor->K2_GetActorLocation();
        if (Distance3D(At, Object.At) > 1.f)
            Object.MovedAt = Now;
        Object.At = At;
        if (!Object.UsedAt)
        {
            if (!Object.Step && Age > 600 && Now - Object.MovedAt > 900)
            {
                Object.Step = 1;
                const bool bGame = IsSet(Actor, "IsArmed");
                AresLog("[Killjoy] nanoswarm pose en (%.0f %.0f %.0f), arme par %s", At.X, At.Y, At.Z, bGame ? "le jeu" : "le GS");
                if (!bGame)
                    CallSimple(Actor, "Event Arm Grenade");
            }
            return true;
        }
        if (Object.Step < 2 && Now - Object.UsedAt > 150)
        {
            Object.Step = 2;
            if (!IsSet(Actor, "HasBeenActivated") && !IsRunning(Actor))
            {
                AresLog("[Killjoy] nanoswarm active par le GS");
                SetRunning(Actor, true, KilljoyOf(Actor));
            }
        }
        if (Object.Step == 2 && Now - Object.UsedAt > 1100)
        {
            Object.Step = 3;
            bool bThere = false;
            for (const FKilljoyObject& Zone : KilljoyObjects)
                bThere |= Zone.Kind == 'Z' && Zone.Born >= Object.UsedAt && Distance3D(Zone.At, At) < 200.f;
            AresLog("[Killjoy] nuage cree par %s", bThere ? "le jeu" : "le GS");
            Object.bDone = !bThere; // cree apres la boucle, voir TickKilljoyObjects
        }
        if (Now - Object.UsedAt > 3000)
        {
            Actor->K2_DestroyActor();
            return false;
        }
        return true;
    }
    case 'Z': // 0,5 s, puis 4 s : 10 degats tous les quarts de seconde
        if (Age > 5000)
        {
            Actor->K2_DestroyActor();
            return false;
        }
        if (Age >= 500 && Age < 4600 && Now >= Object.NextShot && ShotsCount())
        {
            Object.NextShot = Now + 250;
            const FVector At = Object.At;
            BurnZone(KilljoyOf(Actor), false, 10.f, 0.f, "Ability_Killjoy_4", [&](const FVector& Body) { return Distance2D(Body, At) < 480.f && fabsf(Body.Z - At.Z) < 215.f; });
        }
        return true;
    case 'U':
        if (!Object.bDone && (HasWave(Object.Born + 12000) || Age > 13400))
        {
            Object.bDone = true;
            Object.Step = HasWave(Object.Born + 12000) ? 1 : 2; // 2 : onde a creer, voir TickKilljoyObjects
            AresLog("[Killjoy] ultime declenche par %s apres %llu ms", Object.Step == 1 ? "le jeu" : "le GS", Age);
            DetainBots(Object.At);
        }
        if (Age > 15500)
        {
            Actor->K2_DestroyActor();
            return false;
        }
        return true;
    case 'W':
        if (Age > 9500)
        {
            Actor->K2_DestroyActor();
            return false;
        }
        return true;
    }
    return false;
}

static void TickKilljoyObjects()
{
    static uint64 Last = 0;
    const uint64 Now = GetTickCount64();
    const float DeltaTime = min(0.1f, (Now - Last) / 1000.f);
    if (Now == Last)
        return;
    Last = Now;
    for (size_t i = 0; i < KilljoyObjects.size();)
    {
        FKilljoyObject Object = KilljoyObjects[i]; // copie : un appel du jeu peut agrandir la liste
        const bool bKeep = TickKilljoyObject(Object, DeltaTime);
        const char* Missing = nullptr;
        if (bKeep && Object.Kind == 'N' && Object.bDone)
            Missing = "GameObject_Killjoy_4_BeeSwarm_Damage_C";
        if (bKeep && Object.Kind == 'U' && Object.Step == 2)
            Missing = "GameObject_Killjoy_X_Shockwave_C";
        if (Missing)
        {
            Object.bDone = Object.Kind == 'U';
            Object.Step = 3;
        }
        if (bKeep)
            KilljoyObjects[i++] = Object;
        else
            KilljoyObjects.erase(KilljoyObjects.begin() + i);
        if (Missing)
            if (AActor* Fresh = SpawnForSova(Missing, FVector(Object.At.X, Object.At.Y, Object.At.Z + (Object.Kind == 'N' ? 50.f : 0.f)), nullptr))
                AddKilljoyObject(Fresh, Object.Kind == 'N' ? 'Z' : 'W');
    }
}

// --- Touches, pose, reprise ------------------------------------------------------------------
static void PressKilljoyUse(AShooterPlayerController* PC, FKilljoy& Killjoy) // declenche le nanoswarm vise
{
    auto It = UsePressedAt.find(PC);
    if (It == UsePressedAt.end() || Killjoy.UseSeen == It->second)
        return;
    Killjoy.UseSeen = It->second;
    if (IsPlayerDead(PC) || Plant.Start || GetGameState()->Phase != EAresGamePhase::InRound)
        return;
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    const FVector Eye = EyeOf(Body), Way = LookOf(PC->GetControlRotation());
    FKilljoyObject* Best = nullptr;
    float BestScore = 1.f;
    for (FKilljoyObject& Object : KilljoyObjects)
    {
        AActor* Actor = Object.Actor.Actor();
        if (Object.Kind != 'N' || !Actor || Object.UsedAt || GetTickCount64() - Object.MovedAt < 250 || KilljoyOf(Actor) != Body)
            continue;
        const float Along = (Object.At.X - Eye.X) * Way.X + (Object.At.Y - Eye.Y) * Way.Y + (Object.At.Z - Eye.Z) * Way.Z;
        if (Along <= 0.f)
            continue;
        const FVector On(Eye.X + Way.X * Along, Eye.Y + Way.Y * Along, Eye.Z + Way.Z * Along);
        const float Score = Distance3D(On, Object.At) / (40.f + Along * 0.07f); // environ 4 degres
        if (Score >= BestScore)
            continue;
        BestScore = Score;
        Best = &Object;
    }
    if (!Best)
        return;
    AActor* Actor = Best->Actor.Actor();
    Best->UsedAt = GetTickCount64();
    Killjoy.ScanUntil = max(Killjoy.ScanUntil, Best->UsedAt + 3000);
    AresLog("[Killjoy] touche utiliser sur %s", Actor->GetName().c_str());
    UActorComponent* Component = Actor->GetComponentByClass(UUsableComponent::StaticClass());
    UUsableComponent* Usable = Component ? Component->Cast<UUsableComponent>() : nullptr;
    UInteractableUserComponent* User = GetUser(Body);
    if (Usable && User)
        Broadcast(&Usable->OnUseSuccessful, &User); // le blueprint fait la suite
}

static void TickRecall(AShooterPlayerController* PC, FKilljoy& Killjoy, int k) // maintenir la touche du sort : reprise
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    FKilljoyObject* Object = DeviceOf(Body, k ? 'E' : 'Q');
    const bool bKey = IsKeyDown(GetInput(Body), kActivationKeys + 4 + k); // Ability1, Ability2
    const bool bCan = Object && !Object->UsedAt && Now - Object->Born > 700 && !IsPlayerDead(PC) && (k || Object->Step < 2);
    if (bKey && !Killjoy.bKeys[k] && bCan)
        Killjoy.HeldSince[k] = Now;
    if (!bKey)
        Killjoy.HeldSince[k] = 0;
    Killjoy.bKeys[k] = bKey;
    if (Killjoy.HeldSince[k] && Now - Killjoy.HeldSince[k] >= 400) // comme dans le jeu, qui a 0,5 s pour le faire
    {
        Killjoy.HeldSince[k] = 0;
        Killjoy.RecallAt[k] = Now + 500;
    }
    if (!Killjoy.RecallAt[k] || Now < Killjoy.RecallAt[k])
        return;
    Killjoy.RecallAt[k] = 0;
    AActor* Actor = Object ? Object->Actor.Actor() : nullptr;
    const bool bGame = !Actor || Object->UsedAt || IsRunning(Actor);
    AresLog("[Killjoy] %s repris par %s", k ? "tourelle" : "robot d'alarme", bGame ? "le jeu" : "le GS");
    if (Actor)
        Object->UsedAt = Now;
    if (!bGame)
        SetRunning(Actor, true, Body);
    const bool bBuy = GetGameState()->Phase == EAresGamePhase::RoundStarting;
    Killjoy.BackAt[k] = Now + (bBuy ? 2200ull : 22500ull);
}

static void PlaceForGame(AShooterPlayerController* PC, int k)
{
    static const char* const Classes[3] = { "Pawn_Killjoy_Q_StealthAlarmbot_C", "Pawn_Killjoy_E_Turret_C", "GameObject_Killjoy_X_Bomb_C" };
    static const char Kinds[3] = { 'Q', 'E', 'U' };
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    const FVector Eye = EyeOf(Body);
    const FRotator View = PC->GetControlRotation();
    const FVector Way = LookOf(FRotator(0.f, View.Yaw, 0.f));
    FVector At(Eye.X, Eye.Y, Eye.Z), Floor;
    for (float Reach = k == 2 ? 80.f : 200.f; Reach > 30.f; Reach -= 40.f)
        if (IsClear(Eye, FVector(Eye.X + Way.X * (Reach + 40.f), Eye.Y + Way.Y * (Reach + 40.f), Eye.Z), Body, nullptr))
        {
            At = FVector(Eye.X + Way.X * Reach, Eye.Y + Way.Y * Reach, Eye.Z);
            break;
        }
    if (FindFloor(FVector(At.X, At.Y, At.Z - 100.f), Body, nullptr, Floor))
        At = FVector(Floor.X, Floor.Y, Floor.Z + (k == 0 ? 32.f : k == 1 ? 50.f : 0.f));
    AActor* Actor = SpawnForSova(Classes[k], At, nullptr);
    if (!Actor)
        return;
    Actor->Instigator = Body;
    Actor->K2_SetActorLocationAndRotation(At, FRotator(0.f, View.Yaw, 0.f), false, nullptr, true);
    AAresEquippable* Item = FindAbility(Body, KilljoyParts[k]);
    if (k < 2 && Item && FindProperty(Item, "Turret"))
        if (UObject** Slot = ValueOf<UObject*>(Item, "Turret"))
            *Slot = Actor;
    AddKilljoyObject(Actor, Kinds[k]);
}

// Apres une reprise ou une nouvelle manche, le sort doit repartir de son etat de repos.
static void RestKilljoy(AShooterCharacter* Character, const char* Who, bool bReclaim)
{
    for (int k = 0; k < 2; k++)
    {
        AAresEquippable* Item = FindAbility(Character, KilljoyParts[k]);
        UEquippableStateMachineComponent* Machine = Item ? Item->EquippableStateMachine : nullptr;
        if (!Machine || Character->Inventory->CurrentEquippable == Item || (bReclaim && DeviceOf(Character, k ? 'E' : 'Q')))
            continue;
        if (bReclaim)
        {
            UObject* Second = ReadIf(Item, "ReclaimStateMachine");
            UObject* First = ReadIf(Item, "Reclaim_WaitForDeploy");
            UStateComponent* Now = Second ? ((UStateMachineComponent*)Second)->GetCurrentState() : nullptr;
            if (Now && First && Now != First && Now->IsA(UScriptStateComponent::StaticClass()))
            {
                const std::string Before = Now->GetName();
                ((UScriptStateComponent*)Now)->GoToState((UStateComponent*)First, 0.f);
                AresLog("[Killjoy] %s: reprise remise au repos (%s), avant=%s", KilljoyParts[k], Who, Before.c_str());
            }
        }
        UStateComponent* State = Machine->GetCurrentState();
        UStateComponent* Rest = Machine->GetInactiveState();
        if (!State || !Rest || State == Rest || !State->IsA(UScriptStateComponent::StaticClass()))
            continue;
        const std::string Before = State->GetName();
        ((UScriptStateComponent*)State)->GoToState(Rest, 0.f);
        AresLog("[Killjoy] %s remis au repos (%s): %s -> %s", KilljoyParts[k], Who, Before.c_str(), NameOf(Machine->GetCurrentState()).c_str());
    }
}

static void TickKilljoyPlayer(AShooterPlayerController* PC, FKilljoy& Killjoy)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    for (int k = 0; k < 3; k++)
    {
        if (!Killjoy.PlaceAt[k] || Now < Killjoy.PlaceAt[k])
            continue;
        Killjoy.PlaceAt[k] = 0;
        bool bThere = false;
        for (const FKilljoyObject& Object : KilljoyObjects)
            bThere |= Object.Kind == "QEU"[k] && Object.Born + 100 >= Killjoy.PlaceFrom[k];
        AresLog("[Killjoy] %s pose par %s", k == 0 ? "robot d'alarme" : k == 1 ? "tourelle" : "ultime", bThere ? "le jeu" : "le GS");
        if (!bThere && !IsPlayerDead(PC))
            PlaceForGame(PC, k);
    }
    for (int k = 0; k < 2; k++)
    {
        TickRecall(PC, Killjoy, k);
        if (!Killjoy.BackAt[k])
            continue;
        UResourceComponent* Charge = DeviceCharge(Body, k);
        const bool bBack = Charge && Charge->AuthResourceAmount > 0;
        if (!bBack && Now < Killjoy.BackAt[k])
            continue;
        Killjoy.BackAt[k] = 0;
        if (Charge && !bBack)
            SetCharges(Charge, 1);
        AresLog("[Killjoy] charge %s rendue par %s", k ? "de la tourelle" : "du robot d'alarme", bBack ? "le jeu" : "le GS");
        Killjoy.RestAt = Now + 1500;
    }
    if (Killjoy.RestAt && Now >= Killjoy.RestAt)
    {
        Killjoy.RestAt = 0;
        RestKilljoy(Body, "serveur", true);
    }
    PressKilljoyUse(PC, Killjoy);
}

static void TickKilljoy()
{
    const std::vector<FSovaEvent> Events = std::move(KilljoyEvents);
    KilljoyEvents.clear();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (const FSovaEvent& Event : Events)
    {
        UObject* Found = Event.Item.Get();
        AAresEquippable* Item = Found ? Found->Cast<AAresEquippable>() : nullptr;
        for (AShooterPlayerController* PC : Players)
        {
            if (!Item || !OwnsItem(PC->CachedShooterCharacter, Item))
                continue;
            FKilljoy& Killjoy = Killjoys[PC];
            const std::string Name = Item->GetName();
            if (Event.State != "InactiveState")
                Killjoy.ScanUntil = max(Killjoy.ScanUntil, Event.At + 12000);
            for (int k = 0; k < 3; k++)
                if (Event.State == "SpawnActorState" && Name.find(KilljoyParts[k]) == 0)
                {
                    Killjoy.PlaceFrom[k] = Event.At;
                    Killjoy.PlaceAt[k] = Event.At + 400;
                }
            if (Event.State == "ConsumeResourcesState" && Name.find(KilljoyParts[2]) == 0)
                SpendKilljoyUltimate(PC);
        }
    }
    for (auto It = Killjoys.begin(); It != Killjoys.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Killjoys.erase(It) : std::next(It);
    bool bScan = false;
    for (AShooterPlayerController* PC : Players)
        if (IsKilljoy(PC->CachedShooterCharacter))
            bScan |= GetTickCount64() < Killjoys[PC].ScanUntil;
    if (bScan)
        FindKilljoyObjects();
    for (AShooterPlayerController* PC : Players)
        if (IsKilljoy(PC->CachedShooterCharacter))
            TickKilljoyPlayer(PC, Killjoys[PC]);
    if (!KilljoyObjects.empty())
        TickKilljoyObjects();
    TickStowedGuns();
}

static void ResetKilljoy(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FKilljoyObject> Old = std::move(KilljoyObjects);
    KilljoyObjects.clear();
    KilljoyEvents.clear();
    Killjoys.clear();
    if (!bNewRound)
        return;
    for (const FKilljoyObject& Object : Old)
        if (AActor* Actor = Object.Actor.Actor())
            Actor->K2_DestroyActor();
    for (AShooterPlayerController* PC : GetPlayers())
        if (IsKilljoy(PC->CachedShooterCharacter))
            Killjoys[PC].RestAt = GetTickCount64() + 1200;
}

// --- Client ----------------------------------------------------------------------------------
// Tourelle et robot suivent la position recue, comme le robot de Raze. La tourelle garde son
// pied fixe : l'angle recu est celui du canon, donne a son animation.
struct FClientDevice { FKept Actor; bool bTurret = false; float Base = 0.f, Aim = 0.f; uint64 NextLog = 0; int Lines = 0; };
static std::vector<FClientDevice> ClientDevices;

void OnTurretAnimation(UObject* Animation) // Launch.cpp, apres BlueprintUpdateAnimation
{
    UObject* Mesh = Animation ? Animation->Outer : nullptr;
    UObject* Pawn = Mesh ? Mesh->Outer : nullptr;
    for (const FClientDevice& Device : ClientDevices)
        if (Device.bTurret && Device.Actor.Object == Pawn && FindProperty(Animation, "AimRotation"))
            if (FRotator* Aim = ValueOf<FRotator>(Animation, "AimRotation"))
                Aim->Yaw = TurnTo(0.f, Device.Aim - Device.Base, 180.f);
}

static void ClientKilljoyUnsafe()
{
    static std::unordered_map<UClass*, char> Kinds;
    static uint64 NextScan = 0, NextRest = 0;
    static double Last = 0.0;
    const uint64 Now = GetTickCount64();
    const double Clock = ScanClock();
    const float DeltaTime = (float)min(0.1, (Clock - Last) / 1000.0);
    Last = Clock;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return;
    if (Now >= NextScan)
    {
        NextScan = Now + 50;
        for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        {
            auto It = Kinds.find(Character->Class);
            if (It == Kinds.end())
            {
                const std::string Name = Character->Class->GetName();
                It = Kinds.emplace(Character->Class, Name.find("Pawn_Killjoy_E_Turret") == 0 ? 'E' : Name.find("Pawn_Killjoy_Q_") == 0 ? 'Q' : 0).first;
            }
            if (!It->second || Character->bActorIsBeingDestroyed || Character->GetName().find("Default__") == 0)
                continue;
            bool bKnown = false;
            for (const FClientDevice& Device : ClientDevices)
                bKnown |= Device.Actor.Object == Character && Device.Actor.Index == Character->Index;
            if (bKnown)
                continue;
            FClientDevice Fresh;
            Fresh.Actor = FKept(Character);
            Fresh.bTurret = It->second == 'E';
            Fresh.Base = Fresh.Aim = Character->K2_GetActorRotation().Yaw;
            ClientDevices.push_back(Fresh);
        }
    }
    for (size_t i = 0; i < ClientDevices.size();)
    {
        FClientDevice& Device = ClientDevices[i];
        AShooterCharacter* Pawn = (AShooterCharacter*)Device.Actor.Actor();
        if (!Pawn)
        {
            ClientDevices.erase(ClientDevices.begin() + i);
            continue;
        }
        ++i;
        const FRepMovement& Move = Pawn->ReplicatedMovement;
        const FVector At = Pawn->K2_GetActorLocation();
        if (Now >= Device.NextLog && Device.Lines++ < 12)
        {
            Device.NextLog = Now + 1500;
            UObject* Animation = Pawn->Mesh ? Pawn->Mesh->GetAnimInstance() : nullptr;
            const uint8* State = Animation && FindProperty(Animation, "TurretState") ? ValueOf<uint8>(Animation, "TurretState") : nullptr;
            AresLog("[Killjoy] %s vu en (%.0f %.0f %.0f), recu (%.0f %.0f %.0f), pied=%.0f, canon=%.0f, animation=%s, etat=%d", Device.bTurret ? "tourelle" : "robot", At.X, At.Y, At.Z,
                Move.Location.X, Move.Location.Y, Move.Location.Z, Device.Base, Device.Aim, NameOf(Animation).c_str(), State ? (int)*State : -1);
        }
        if (Move.Location.X == 0.f && Move.Location.Y == 0.f)
            continue;
        if (UCharacterMovementComponent* Movement = Pawn->CharacterMovement)
        {
            Movement->NetworkSmoothingMode = ENetworkSmoothingMode::Disabled;
            Movement->SetComponentTickEnabled(false);
            Movement->Velocity = Move.LinearVelocity;
        }
        const float Part = Distance3D(At, Move.Location) > 400.f ? 1.f : 1.f - expf(-18.f * DeltaTime);
        const FVector To(At.X + (Move.Location.X - At.X) * Part, At.Y + (Move.Location.Y - At.Y) * Part, At.Z + (Move.Location.Z - At.Z) * Part);
        Device.Aim += TurnTo(0.f, Move.Rotation.Yaw - Device.Aim, 180.f) * Part;
        Pawn->K2_SetActorLocationAndRotation(To, FRotator(0.f, Device.bTurret ? Device.Base : Device.Aim, 0.f), false, nullptr, true);
        const float Low = Device.bTurret ? -50.f : -30.f;
        if (Pawn->Mesh && fabsf(Pawn->Mesh->RelativeLocation.X) + fabsf(Pawn->Mesh->RelativeLocation.Y) + fabsf(Pawn->Mesh->RelativeLocation.Z - Low) > 1.f)
        {
            FHitResult Hit{};
            Pawn->Mesh->K2_SetRelativeLocation(FVector(0.f, 0.f, Low), false, &Hit, true);
        }
    }

    if (Now < NextRest)
        return;
    NextRest = Now + 400;
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    AShooterPlayerController* Me = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    if (!Me || !IsKilljoy(Me->CachedShooterCharacter))
        return;
    static std::unordered_map<UObject*, int> Late;
    for (int k = 0; k < 2; k++)
    {
        AAresEquippable* Item = FindAbility(Me->CachedShooterCharacter, KilljoyParts[k]);
        UEquippableStateMachineComponent* Machine = Item ? Item->EquippableStateMachine : nullptr;
        UObject* Mine = Machine ? *(UObject**)(__int64(Machine) + 0x1A8) : nullptr; // etat predit
        UObject* Real = Machine ? *(UObject**)(__int64(Machine) + 0x1B0) : nullptr; // etat du serveur
        const bool bLate = Mine && Real && Mine != Real && Real->GetName() == "InactiveState" && Mine->GetName() == "SyncState_FinishUnequip";
        Late[Item] = bLate ? Late[Item] + 1 : 0;
        if (Late[Item] >= 3)
        {
            Late[Item] = 0;
            RestKilljoy(Me->CachedShooterCharacter, "client", false);
            break;
        }
    }
}

static void ClientKilljoy() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientKilljoyUnsafe))
    {
        bBroken = true;
        ClientDevices.clear();
        AresLog("[Killjoy] ERREUR : suivi de la tourelle et du robot coupe");
    }
}

// Raze (Clay), inclus par Abilities.inl, apres Thorne.inl.
//
// Le jeu lance et affiche les projectiles. Le GS surveille chacun d'eux : quand il disparait, il
// calcule les degats de son explosion, et complete ce qui manque (sous-grenades, detonation,
// saut du satchel). Le robot est conduit par le GS, comme les bots.

struct FRazeObject
{
    FKept Actor, Thrower;
    char Kind = 0; // C grenade, S sous-grenade, Q satchel, X roquette, B robot
    FVector At;
    uint64 Born = 0, MovedAt = 0, GoneAt = 0;
    float Damage = 0.f, Least = 0.f, Inner = 0.f, Outer = 0.f;
    // robot
    int Step = 0; // 0 tombe, 1 se deplie, 2 roule, 3 va exploser, 4 explose
    uint64 StepAt = 0;
    float Yaw = 0.f;
    int Prey = -1;
    FEffectID Moving{};
    FVector Drive;            // position voulue : le jeu poussait aussi le robot, deux fois trop vite
    bool bSpotted = false;
    uint64 MoodAt = 0;
};
static std::vector<FRazeObject> RazeObjects;
static std::vector<FSovaEvent> RazeEvents;

struct FRaze
{
    uint64 ScanUntil = 0, DetonateAt = 0, RobotAt = 0, RobotFrom = 0;
    uint64 JumpAt = 0; // saut du satchel a verifier
    FVector JumpFrom;
    bool bKey = false;
};
static std::unordered_map<AShooterPlayerController*, FRaze> Razes;

static bool IsRaze(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Clay") == 0; }

static void OnRazeState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!RazeEvents.empty() && RazeEvents.back().Item.Object == Ability && RazeEvents.back().State == Name && Now - RazeEvents.back().At < 60)
        return;
    if (RazeEvents.size() < 100)
        RazeEvents.push_back({ FKept(Ability), Name, Now });
}

// --- Explosions ------------------------------------------------------------------------------
static bool BlastReaches(const FVector& From, const FVector& To, AActor* A, AActor* B)
{
    // Part a 20 unites de l'objet, vers la victime : colle a un mur, il est a moitie dedans.
    const float Length = Distance3D(From, To);
    if (Length < 40.f)
        return true;
    const float Part = 20.f / Length;
    return IsClear(FVector(From.X + (To.X - From.X) * Part, From.Y + (To.Y - From.Y) * Part, From.Z + (To.Z - From.Z) * Part), To, A, B);
}

static void RazeBlast(const FRazeObject& Object)
{
    if (!ShotsCount() || Object.Damage <= 0.f)
        return;
    UObject* Kept = Object.Thrower.Get();
    AShooterCharacter* Thrower = Kept ? Kept->Cast<AShooterCharacter>() : nullptr;
    AShooterPlayerController* Killer = PlayerOf(Thrower);
    const char* Part = Object.Kind == 'Q' ? "Ability_Clay_Q" : Object.Kind == 'X' ? "Ability_Clay_X" : Object.Kind == 'B' ? "Ability_Clay_E" : "Ability_Clay_4";
    AAresEquippable* Item = Thrower ? FindAbility(Thrower, Part) : nullptr;
    AActor* Self = Object.Actor.Actor();
    auto DamageAt = [&](AShooterCharacter* Character) {
        const FVector Body = Character->K2_GetActorLocation();
        const float Distance = max(0.f, Distance3D(Body, Object.At) - 40.f);
        if (Distance > Object.Outer)
            return 0.f;
        if (!BlastReaches(Object.At, Body, Character, Self) && !BlastReaches(Object.At, FVector(Body.X, Body.Y, Body.Z + 60.f), Character, Self))
            return 0.f;
        const float Part = min(1.f, max(0.f, Distance - Object.Inner) / max(1.f, Object.Outer - Object.Inner));
        return floorf(Object.Damage - (Object.Damage - Object.Least) * Part);
    };
    int Hits = 0;
    for (FBot& Bot : Bots)
    {
        const float Damage = Bot.Pawn && !Bot.bDead ? DamageAt(Bot.Pawn) : 0.f;
        if (Damage <= 0.f)
            continue;
        ++Hits;
        const FVector Body = Bot.Pawn->K2_GetActorLocation();
        HitBot(Bot, Killer, Item, Damage, false, Body, FVector(0.f, 0.f, 1.f));
        if (!Bot.bDead)
            Bot.NextGoal = 0;
    }
    if (Object.Kind != 'Q' && Object.Kind != 'B') // Raze se blesse avec grenade et roquette
        for (AShooterPlayerController* PC : GetPlayers())
        {
            const float Damage = IsPlayerDead(PC) ? 0.f : DamageAt(PC->CachedShooterCharacter);
            if (Damage > 0.f && Hurt(PC->CachedShooterCharacter, Damage, true))
                KillPlayer(PC, "son explosion");
        }
    AresLog("[Raze] explosion %c en (%.0f %.0f %.0f), %.0f/%.0f degats: %d bot(s) touche(s)", Object.Kind, Object.At.X, Object.At.Y, Object.At.Z, Object.Damage, Object.Least, Hits);
}

static void ReadBlast(FRazeObject& Object, AActor* Actor) // le satchel change de degats une fois arme
{
    UActorComponent* Blast = Actor->GetComponentByClass(URadialDamageProjectileEffectComponent::StaticClass());
    auto Read = [&](const char* Name, float& Out) {
        if (const float* Value = Blast ? ValueOf<float>(Blast, Name) : nullptr)
            if (*Value > 0.f && *Value < 5000.f)
                Out = *Value;
    };
    Read("ExplosionDamage", Object.Damage);
    Read("ExplosionMinimumDamage", Object.Least);
    Read("ExplosionInnerRadius", Object.Inner);
    Read("ExplosionRadius", Object.Outer);
}

// --- Objets ----------------------------------------------------------------------------------
static void AddRazeObject(AActor* Actor, char Kind)
{
    for (const FRazeObject& Known : RazeObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FRazeObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.At = Actor->K2_GetActorLocation();
    Fresh.Born = Fresh.MovedAt = Fresh.StepAt = GetTickCount64();
    Fresh.Yaw = Actor->K2_GetActorRotation().Yaw;
    AShooterCharacter* Thrower = ThrowerOf(Actor->Class->GetName(), Fresh.At);
    if (!Actor->Instigator)
        Actor->Instigator = Thrower;
    Fresh.Thrower = FKept(Thrower);
    Actor->bAlwaysRelevant = true;
    // Valeurs des blueprints, au cas ou le composant serait introuvable.
    if (Kind == 'X') { Fresh.Damage = 150.f; Fresh.Least = 30.f; Fresh.Inner = 400.f; Fresh.Outer = 700.f; }
    else if (Kind == 'Q') { Fresh.Damage = 15.f; Fresh.Least = 5.f; Fresh.Inner = 200.f; Fresh.Outer = 500.f; }
    else if (Kind == 'B') { Fresh.Damage = 125.f; Fresh.Least = 50.f; Fresh.Inner = 200.f; Fresh.Outer = 600.f; }
    else { Fresh.Damage = 55.f; Fresh.Least = 15.f; Fresh.Inner = 250.f; Fresh.Outer = 600.f; }
    if (Kind == 'B')
    {
        AShooterCharacter* Robot = (AShooterCharacter*)Actor;
        Robot->ServerCosmeticDeathTimestamp = -1.f; // 0 : le client le croit mort, voir SpawnBot
        if (Thrower)
            Fresh.Yaw = Thrower->K2_GetActorRotation().Yaw;
        Actor->SetReplicates(true);
        Robot->SetReplicateMovement(true);
        Actor->ForceNetUpdate();
    }
    else
        ReadBlast(Fresh, Actor);
    AresLog("[Raze] %c %s en (%.0f %.0f %.0f), lanceur=%s, degats=%.0f", Kind, Actor->GetName().c_str(), Fresh.At.X, Fresh.At.Y, Fresh.At.Z, NameOf(Actor->Instigator).c_str(), Fresh.Damage);
    RazeObjects.push_back(Fresh);
}

static void FindRazeObjects()
{
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [&](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("Projectile_Clay_4_ProjectilePrimary") == 0 ? 'C' : Class.find("Projectile_Clay_4_ProjectileSecondary") == 0 ? 'S'
                : Class.find("Projectile_Clay_Q_") == 0 ? 'Q' : Class.find("Projectile_Clay_X_") == 0 ? 'X' : Class.find("Pawn_Clay_E_") == 0 ? 'B' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddRazeObject(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        Look(Character);
}

static void SetShotVelocity(AActor* Projectile, const FVector& Velocity)
{
    UActorComponent* Component = Projectile->GetComponentByClass(UMovementComponent::StaticClass());
    if (Component)
        ((UMovementComponent*)Component)->Velocity = Velocity;
}

static void ThrowBomblets(const FRazeObject& Object) // si le jeu ne l'a pas fait
{
    UClass* Class = ClassNamed("Projectile_Clay_4_ProjectileSecondary_C");
    const FVector At(Object.At.X, Object.At.Y, Object.At.Z + 25.f);
    int Count = 0;
    for (int i = 0; Class && i < 4; i++)
    {
        const float Turn = (45.f + 90.f * i) * 0.01745329f;
        const FVector Velocity(cosf(Turn) * 308.f, sinf(Turn) * 308.f, 845.f); // 900, a 70 degres
        AActor* Actor = SpawnActorUnfinished<AActor>(Class, At, FRotator(), nullptr);
        if (!Actor)
            continue;
        UObject* Thrower = Object.Thrower.Get();
        Actor->Instigator = Thrower ? Thrower->Cast<APawn>() : nullptr;
        Actor->bAlwaysRelevant = true;
        SetShotVelocity(Actor, Velocity);
        FinishSpawnActor(Actor, At, FRotator());
        SetShotVelocity(Actor, Velocity);
        Actor->SetReplicates(true);
        ++Count;
    }
    AresLog("[Raze] sous-grenades lancees par le GS: %d", Count);
}

// --- Robot -----------------------------------------------------------------------------------
static bool SeesPrey(const FRazeObject& Robot, const FVector& Eye, FBot& Bot, float Range, float Cone)
{
    if (!Bot.Pawn || Bot.bDead)
        return false;
    const FVector Body = Bot.Pawn->K2_GetActorLocation();
    const float Distance = Distance2D(Body, Eye);
    if (Distance > Range || fabsf(Body.Z - Eye.Z) > 500.f)
        return false;
    float Turn = fmodf(YawTo(Eye, Body) - Robot.Yaw, 360.f);
    Turn = Turn > 180.f ? Turn - 360.f : Turn < -180.f ? Turn + 360.f : Turn;
    return (fabsf(Turn) < Cone || Distance < 250.f) && IsClear(Eye, Body, Bot.Pawn, Robot.Actor.Actor());
}

static void RobotEffect(AShooterCharacter* Robot, const char* Name, FEffectID* ID)
{
    UClass* Effect = ClassNamed(Name);
    if (!Effect || !Effect->Outer)
        return;
    const std::string Path = Effect->Outer->Name.GetRawString();
    SendPawnEffect(Robot, std::wstring(Path.begin(), Path.end()), nullptr, ID);
}

static void RobotMood(FRazeObject& Object, AShooterCharacter* Robot, bool bSpotted) // cherche, ou poursuit
{
    const uint64 Now = GetTickCount64();
    if (Object.bSpotted == bSpotted || Now - Object.MoodAt < 700)
        return;
    Object.bSpotted = bSpotted;
    Object.MoodAt = Now;
    if (UActorComponent* Component = Robot->GetComponentByClass(UEffectManagerComponent::StaticClass()))
        SendStop((UEffectManagerComponent*)Component, &Object.Moving);
    RobotEffect(Robot, bSpotted ? "FXC_Clay_E_MoveSpotted_C" : "FXC_Clay_E_MoveNormal_C", &Object.Moving);
}

static void RobotStep(FRazeObject& Object, AShooterCharacter* Robot, float DeltaTime)
{
    const float Half = Robot->CapsuleComponent ? Robot->CapsuleComponent->GetScaledCapsuleHalfHeight() : 32.f;
    const FVector Center = Object.Drive;
    FVector Feet(Center.X, Center.Y, Center.Z - Half - 2.f);
    const FVector Eye(Center.X, Center.Y, Center.Z + 20.f);

    // Voit un ennemi devant lui, a 15 m ; ne le lache qu'a 20 m ou derriere un mur.
    FBot* Prey = nullptr;
    for (FBot& Bot : Bots)
        if (Bot.Index == Object.Prey && SeesPrey(Object, Eye, Bot, 2000.f, 180.f))
            Prey = &Bot;
    if (!Prey)
        for (FBot& Bot : Bots)
            if (SeesPrey(Object, Eye, Bot, 1500.f, 50.f) && (!Prey || Distance2D(Eye, Bot.Pawn->K2_GetActorLocation()) < Distance2D(Eye, Prey->Pawn->K2_GetActorLocation())))
                Prey = &Bot;
    const int Found = Prey ? Prey->Index : -1;
    if (Found != Object.Prey)
    {
        AresLog("[Raze] robot: %s %d", Prey ? "poursuit le bot" : "perd le bot", Prey ? Found : Object.Prey);
        Object.Prey = Found;
    }
    if (Prey)
    {
        const FVector Body = Prey->Pawn->K2_GetActorLocation();
        if (Distance2D(Body, Eye) < 250.f)
        {
            Object.Step = 3;
            Object.StepAt = GetTickCount64();
            if (Robot->CharacterMovement)
                Robot->CharacterMovement->Velocity = FVector(0.f, 0.f, 0.f);
            if (UActorComponent* Component = Robot->GetComponentByClass(UEffectManagerComponent::StaticClass()))
                SendStop((UEffectManagerComponent*)Component, &Object.Moving);
            if (UClass* Effect = ClassNamed("FXC_Clay_E_Popup_C"))
            {
                const std::string Path = Effect->Outer->Name.GetRawString();
                SendPawnEffect(Robot, std::wstring(Path.begin(), Path.end()), nullptr, nullptr);
            }
            AresLog("[Raze] robot: va exploser");
            return;
        }
        Object.Yaw = TurnTo(Object.Yaw, YawTo(Feet, Body), 420.f * DeltaTime);
    }
    RobotMood(Object, Robot, Prey != nullptr);

    const float Speed = Prey ? 700.f : 630.f, Length = Speed * DeltaTime;
    const float X = cosf(Object.Yaw * 0.01745329f), Y = sinf(Object.Yaw * 0.01745329f);
    const FVector Low(Feet.X, Feet.Y, Feet.Z + 40.f), Ahead(Low.X + X * (Length + 30.f), Low.Y + Y * (Length + 30.f), Low.Z);
    FVector Velocity(0.f, 0.f, 0.f), Floor;
    TArray<AActor*> Ignored;
    Ignored.Add(Robot);
    if (AActor* Thrower = Object.Thrower.Actor())
        Ignored.Add(Thrower);
    FHitResult Hit{};
    const bool bWall = UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), Low, Ahead, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f);
    if (bWall) // rebondit
    {
        const float Flat = sqrtf(Hit.ImpactNormal.X * Hit.ImpactNormal.X + Hit.ImpactNormal.Y * Hit.ImpactNormal.Y);
        if (Flat > 0.1f)
        {
            const float U = Hit.ImpactNormal.X / Flat, V = Hit.ImpactNormal.Y / Flat, Into = X * U + Y * V;
            Object.Yaw = atan2f(Y - 2.f * Into * V, X - 2.f * Into * U) * 57.29578f;
            static uint64 NextBounce = 0;
            if (GetTickCount64() >= NextBounce)
            {
                NextBounce = GetTickCount64() + 300;
                RobotEffect(Robot, X * V - Y * U > 0.f ? "FXC_Clay_E_BounceRight_C" : "FXC_Clay_E_BounceLeft_C", nullptr);
            }
        }
        else
            Object.Yaw += 180.f;
    }
    else if (IsIced(Low, Ahead, Robot, nullptr))
        Object.Yaw += 180.f;
    else if (FindFloor(FVector(Feet.X + X * Length, Feet.Y + Y * Length, Feet.Z - 40.f), Robot, Object.Thrower.Actor(), Floor))
    {
        // Il descend des marches et des rebords, sans traverser le vide d'un coup.
        const float Z = max(Floor.Z, Feet.Z - 900.f * DeltaTime);
        Feet = FVector(Feet.X + X * Length, Feet.Y + Y * Length, Z);
        Velocity = FVector(X * Speed, Y * Speed, 0.f);
    }
    else
        Object.Yaw += 180.f;

    Object.Drive = FVector(Feet.X, Feet.Y, Feet.Z + Half + 2.f);
    Robot->K2_SetActorLocationAndRotation(Object.Drive, FRotator(0.f, Object.Yaw, 0.f), false, nullptr, true);
    if (UCharacterMovementComponent* Movement = Robot->CharacterMovement)
    {
        Movement->Velocity = Velocity;
        Movement->Acceleration = FVector(Velocity.X * 5.f, Velocity.Y * 5.f, 0.f);
    }
}

static bool TickRobot(FRazeObject& Object, AShooterCharacter* Robot, float DeltaTime) // faux : fini
{
    const uint64 Now = GetTickCount64();
    UCharacterMovementComponent* Movement = Robot->CharacterMovement;
    if (Object.Step == 0) // le blueprint attend qu'il touche le sol pour se deplier
    {
        const bool bWalks = Movement && Movement->MovementMode == EMovementMode::MOVE_Walking;
        if (!bWalks && Now - Object.Born < 1500)
            return true;
        FVector Floor;
        if (!bWalks && Movement && FindFloor(Object.At, Robot, Object.Thrower.Actor(), Floor))
        {
            Robot->K2_SetActorLocation(FVector(Floor.X, Floor.Y, Floor.Z + 36.f), false, nullptr, true);
            Movement->SetMovementMode(EMovementMode::MOVE_Walking, 0);
        }
        AresLog("[Raze] robot au sol (%s), controleur=%s", bWalks ? "par le jeu" : "par le GS", NameOf(Robot->Controller).c_str());
        Object.Step = 1;
        Object.StepAt = Now;
        return true;
    }
    if (Object.Step == 1)
    {
        if (Now - Object.StepAt < 650)
            return true;
        // Coupe l'intelligence du jeu, ses minuteurs et sa physique : le GS conduit.
        CallSimple(Robot, "PrepareBoombaForDeath");
        if (Movement)
        {
            Movement->SetMovementMode(EMovementMode::MOVE_None, 0);
            Movement->SetComponentTickEnabled(false);
        }
        Object.Drive = Robot->K2_GetActorLocation();
        RobotEffect(Robot, "FXC_Clay_E_MoveNormal_C", &Object.Moving);
        Object.Step = 2;
        Object.StepAt = Now;
        AresLog("[Raze] robot en route, angle=%.0f", Object.Yaw);
        return true;
    }
    if (Object.Step == 2)
    {
        if (Now - Object.StepAt > 10000)
        {
            AresLog("[Raze] robot: temps ecoule");
            if (UActorComponent* Component = Robot->GetComponentByClass(UEffectManagerComponent::StaticClass()))
                SendStop((UEffectManagerComponent*)Component, &Object.Moving);
            if (!CallSimple(Robot, "Event Finish Expiration") || !Robot->bActorIsBeingDestroyed)
                Robot->K2_DestroyActor();
            return false;
        }
        if (GetGameState()->Phase == EAresGamePhase::InRound)
            RobotStep(Object, Robot, DeltaTime);
        // Sinon le client peut lire sa position par rapport au sol ou il s'est pose.
        *(UObject**)(__int64(Robot) + 0x428) = nullptr; // BasedMovement.MovementBase
        *(bool*)(__int64(Robot) + 0x428 + 0x2C) = false;
        Robot->ForceNetUpdate();
        static uint64 Next = 0;
        if (Now >= Next)
        {
            Next = Now + 1000;
            const FVector At = Robot->K2_GetActorLocation();
            AresLog("[Raze] robot en (%.0f %.0f %.0f), angle=%.0f, cible=%d", At.X, At.Y, At.Z, Object.Yaw, Object.Prey);
        }
        return true;
    }
    if (Now - Object.StepAt < 600)
        return true;
    Object.At = Robot->K2_GetActorLocation();
    const FRazeObject Done = Object;
    std::vector<std::pair<int, float>> Before; // si le jeu inflige deja ses degats, on repart d'avant
    for (FBot& Bot : Bots)
        if (UDamageSectionComponent* Health = Bot.Pawn && !Bot.bDead ? GetSection(Bot.Pawn, EDamageSectionType::Health) : nullptr)
            Before.push_back({ Bot.Index, Health->Life });
    CallSimple(Robot, "DealDamage"); // explosion visible, puis destruction
    for (FBot& Bot : Bots)
        for (auto& Pair : Before)
            if (Pair.first == Bot.Index && Bot.Pawn && !Bot.bDead)
                if (UDamageSectionComponent* Health = GetSection(Bot.Pawn, EDamageSectionType::Health))
                    if (Health->Life < Pair.second)
                    {
                        AresLog("[Raze] degats du jeu sur le bot %d: %.0f -> %.0f", Bot.Index, Pair.second, Health->Life);
                        SetLife(Health, Pair.second);
                    }
    RazeBlast(Done);
    if (!Robot->bActorIsBeingDestroyed)
        Robot->K2_DestroyActor();
    return false;
}

// --- Boucle ----------------------------------------------------------------------------------
static void TickRazeObjects()
{
    static uint64 Last = 0;
    const uint64 Now = GetTickCount64();
    const float DeltaTime = min(0.1f, (Now - Last) / 1000.f);
    if (Now == Last)
        return;
    Last = Now;
    for (size_t i = 0; i < RazeObjects.size();) // une explosion peut agrandir la liste : indices
    {
        AActor* Actor = RazeObjects[i].Actor.Actor();
        const uint64 Age = Now - RazeObjects[i].Born;
        if (RazeObjects[i].Kind == 'B')
        {
            FRazeObject Robot = RazeObjects[i];
            const bool bKeep = Actor && TickRobot(Robot, (AShooterCharacter*)Actor, DeltaTime);
            if (!Actor)
                AresLog("[Raze] robot disparu, etape %d", Robot.Step);
            if (bKeep)
                RazeObjects[i++] = Robot;
            else
                RazeObjects.erase(RazeObjects.begin() + i);
            continue;
        }
        if (Actor)
        {
            FRazeObject& Object = RazeObjects[i];
            const FVector At = Actor->K2_GetActorLocation();
            if (Distance3D(At, Object.At) > 1.f)
                Object.MovedAt = Now;
            Object.At = At;
            if (Object.Kind == 'Q')
                ReadBlast(Object, Actor);
            const uint64 Still = Now - Object.MovedAt;
            bool bNear = false; // la roquette explose aussi au contact d'un bot
            if (Object.Kind == 'X')
                for (FBot& Bot : Bots)
                    bNear |= Bot.Pawn && !Bot.bDead && Distance3D(Bot.Pawn->K2_GetActorLocation(), At) < 75.f;
            const char* Why = nullptr;
            if (Object.Kind == 'C' && Age > 2400)
                Why = "grenade";
            else if (Object.Kind == 'S' && ((Age > 1500 && Still > 400) || Age > 5000))
                Why = "sous-grenade";
            else if (Object.Kind == 'X' && (bNear || (Age > 250 && Still > 120) || Age > 10500))
                Why = "roquette";
            else if (Object.Kind == 'Q' && Age > 5600)
                Why = "satchel";
            if (Why)
            {
                AresLog("[Raze] %s declenchee par le GS (%s)", Why, bNear ? "contact" : Still > 100 ? "arretee" : "temps");
                Actor->K2_DestroyActor();
            }
            ++i;
            continue;
        }

        FRazeObject Object = RazeObjects[i];
        if (!Object.GoneAt) // vient d'exploser
        {
            RazeObjects[i].GoneAt = Now;
            RazeBlast(Object);
            for (auto& Pair : Razes)
            {
                Pair.second.ScanUntil = max(Pair.second.ScanUntil, Now + 2000);
                if (Object.Kind == 'Q' && Object.Damage > 0.f && Pair.first->CachedShooterCharacter == Object.Thrower.Get())
                {
                    Pair.second.JumpAt = Now + 60;
                    Pair.second.JumpFrom = Object.At;
                }
            }
        }
        if (Object.Kind == 'C' && Now - RazeObjects[i].GoneAt < 700)
        {
            ++i;
            continue;
        }
        if (Object.Kind == 'C')
        {
            bool bThere = false;
            for (const FRazeObject& Other : RazeObjects)
                bThere |= Other.Kind == 'S' && Other.Born + 50 >= Object.GoneAt;
            if (!bThere && ShotsCount())
                ThrowBomblets(Object);
        }
        RazeObjects.erase(RazeObjects.begin() + i);
    }
}

static void TickRazeAbilities(AShooterPlayerController* PC, FRaze& Raze)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    FRazeObject* Satchel = nullptr;
    for (FRazeObject& Object : RazeObjects)
        if (Object.Kind == 'Q' && !Object.GoneAt && Object.Thrower.Get() == Character)
            Satchel = &Object;

    // La touche du satchel, quand un est deja lance, le fait exploser.
    const bool bKey = IsKeyDown(GetInput(Character), kActivationKeys + 4);
    if (bKey && !Raze.bKey && Satchel && Now - Satchel->Born > 350 && !IsPlayerDead(PC) && !Raze.DetonateAt)
        Raze.DetonateAt = Now + 150;
    Raze.bKey = bKey;
    if (Raze.DetonateAt && Now >= Raze.DetonateAt)
    {
        Raze.DetonateAt = 0;
        AActor* Actor = Satchel ? Satchel->Actor.Actor() : nullptr;
        AresLog("[Raze] detonation %s", Actor ? "par le GS" : "par le jeu");
        if (Actor)
            Actor->K2_DestroyActor();
    }

    if (Raze.JumpAt && Now >= Raze.JumpAt)
    {
        Raze.JumpAt = 0;
        const FVector Body = Character->K2_GetActorLocation();
        const float X = Body.X - Raze.JumpFrom.X, Y = Body.Y - Raze.JumpFrom.Y, Z = Body.Z - Raze.JumpFrom.Z, Length = max(1.f, sqrtf(X * X + Y * Y + Z * Z));
        if (Length < 540.f && !IsPlayerDead(PC))
        {
            const int Modules = Character->ForceModuleManager ? Character->ForceModuleManager->GetActiveForceModuleCount() : 0;
            const FVector Speed = Character->CharacterMovement ? Character->CharacterMovement->Velocity : FVector(0.f, 0.f, 0.f);
            const bool bGame = Modules > 0 || fabsf(Speed.Z) > 300.f;
            if (!bGame && BlastReaches(Raze.JumpFrom, Body, Character, nullptr))
                Character->LaunchCharacter(FVector(X / Length * 1100.f, Y / Length * 1100.f, max(0.f, Z / Length) * 700.f + 325.f), true, true);
            AresLog("[Raze] saut du satchel par %s: modules=%d vitesse=(%.0f %.0f %.0f) distance=%.0f", bGame ? "le jeu" : "le GS", Modules, Speed.X, Speed.Y, Speed.Z, Length);
        }
    }

    if (Raze.RobotAt && Now >= Raze.RobotAt)
    {
        Raze.RobotAt = 0;
        bool bThere = false;
        for (const FRazeObject& Object : RazeObjects)
            bThere |= Object.Kind == 'B' && Object.Born + 100 >= Raze.RobotFrom;
        AresLog("[Raze] robot pose par %s", bThere ? "le jeu" : "le GS");
        if (!bThere && !IsPlayerDead(PC))
        {
            const FVector Body = Character->K2_GetActorLocation();
            const float Yaw = PC->GetControlRotation().Yaw * 0.01745329f;
            const FVector At(Body.X + cosf(Yaw) * 100.f, Body.Y + sinf(Yaw) * 100.f, Body.Z + 10.f);
            if (AActor* Robot = SpawnForSova("Pawn_Clay_E_Boomba_C", At, nullptr))
            {
                Robot->K2_SetActorLocationAndRotation(At, FRotator(0.f, PC->GetControlRotation().Yaw, 0.f), false, nullptr, true);
                AddRazeObject(Robot, 'B');
            }
        }
    }
}

static void TickRaze()
{
    const std::vector<FSovaEvent> Events = std::move(RazeEvents);
    RazeEvents.clear();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (const FSovaEvent& Event : Events)
    {
        UObject* Found = Event.Item.Get();
        AAresEquippable* Item = Found ? Found->Cast<AAresEquippable>() : nullptr;
        for (AShooterPlayerController* PC : Players)
        {
            if (!Item || !OwnsItem(PC->CachedShooterCharacter, Item))
                continue;
            FRaze& Raze = Razes[PC];
            const std::string Name = Item->GetName();
            if (Event.State != "InactiveState")
                Raze.ScanUntil = max(Raze.ScanUntil, Event.At + 12000);
            if (Name.find("Ability_Clay_E") == 0 && Event.State == "SpawnActorState")
            {
                Raze.RobotFrom = Event.At;
                Raze.RobotAt = Event.At + 350;
            }
            // Le jeu passe par cet etat sans rien depenser : l'ultime restait pret toute la manche.
            if (Name.find("Ability_Clay_X") == 0 && Event.State == "ConsumeResourcesState" && !AbilitiesAreFree())
            {
                UResourceComponent* Charge = GetUltimate(PC);
                AShooterPlayerState* State = GetShooterState(PC);
                if (Charge && State)
                {
                    const int Before = Charge->AuthResourceAmount;
                    SetCharges(Charge, 0);
                    State->NumUltimatePoints = 0;
                    State->ForceNetUpdate();
                    UltimateUsed[PC] = false; // les points gagnes ensuite dans la manche comptent
                    AresLog("[Raze] ultime depensee, charge %d -> %d", Before, Charge->AuthResourceAmount);
                }
            }
            if (Name.find("Ability_Clay_Q") == 0 && Event.State.find("Detonated") != std::string::npos)
                Raze.DetonateAt = Event.At + 120;
        }
    }
    for (auto It = Razes.begin(); It != Razes.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Razes.erase(It) : std::next(It);
    bool bScan = false;
    for (AShooterPlayerController* PC : Players)
        if (IsRaze(PC->CachedShooterCharacter))
            bScan |= GetTickCount64() < Razes[PC].ScanUntil;
    if (bScan)
        FindRazeObjects();
    for (AShooterPlayerController* PC : Players)
        if (IsRaze(PC->CachedShooterCharacter))
            TickRazeAbilities(PC, Razes[PC]);
    if (!RazeObjects.empty())
        TickRazeObjects();
}

static void ResetRaze(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FRazeObject> Old = std::move(RazeObjects);
    RazeObjects.clear();
    RazeEvents.clear();
    Razes.clear();
    if (bNewRound)
        for (const FRazeObject& Object : Old)
            if (AActor* Actor = Object.Actor.Actor())
                Actor->K2_DestroyActor();
}

// --- Client ----------------------------------------------------------------------------------
// Le jeu n'applique pas au robot la position recue : il restait en l'air, la ou il est lance.
//
// Sons du robot : ceux des effets du jeu ne sortaient pas. Le client les joue sur le robot.
struct FRobotCue { FKept Robot; std::string Effect; uint64 At = 0; };
static std::vector<FRobotCue> RobotCues;
struct FRobotVoice
{
    FKept Robot, Loop, Shots;
    std::string Playing; // boucle en cours
    uint64 Since = 0, Retry = 0, NextTime = 0, CheckAt = 0;
    int Tries = 0;
};
static std::vector<FRobotVoice> RobotVoices;

void OnClientEffect(UObject* Manager, const void* Params) // Launch.cpp
{
    UObject* Pawn = Manager ? Manager->Outer : nullptr;
    UClass* Effect = Params ? *(UClass**)Params : nullptr;
    if (!Pawn || !Pawn->Class || !Effect || RobotCues.size() > 50)
        return;
    static std::unordered_map<UClass*, bool> Kinds;
    auto It = Kinds.find(Pawn->Class);
    if (It == Kinds.end())
        It = Kinds.emplace(Pawn->Class, Pawn->Class->GetName().find("Pawn_Clay_E_") == 0).first;
    if (It->second)
        RobotCues.push_back({ FKept(Pawn), Effect->GetName(), GetTickCount64() });
}

static UAkAudioEvent* SoundNamed(const std::string& Name)
{
    static std::unordered_map<std::string, FKept> Known;
    static std::unordered_map<std::string, uint64> Again;
    if (UObject* Found = Known[Name].Get())
        return (UAkAudioEvent*)Found;
    if (GetTickCount64() < Again[Name])
        return nullptr;
    Again[Name] = GetTickCount64() + 3000;
    for (UAkAudioEvent* Event : GetObjectsOfClass<UAkAudioEvent>())
        if (Event->GetName().find("_Boomba_") != std::string::npos || Event->GetName() == Name)
            Known[Event->GetName()] = FKept(Event);
    return (UAkAudioEvent*)Known[Name].Get();
}

static UAresAudioComponent* RobotSpeaker(FKept& Kept, AActor* Robot)
{
    if (UObject* Found = Kept.Get())
        return (UAresAudioComponent*)Found;
    UClass* Class = ClassNamed("BaseAudioComponent_C");
    UAresAudioComponent* Speaker = UAresAudioComponent::AresCreateAudioComponentForActor(Class ? Class : UAresAudioComponent::StaticClass(), Robot, Robot->K2_GetRootComponent(), FName(), FVector(0.f, 0.f, 0.f), FRotator(), false, true);
    Kept = FKept(Speaker);
    if (!Speaker)
        return nullptr;
    Speaker->bEnableOcclusion = false;
    struct { FString Group, State; } Side{ FString(L"Perspective"), FString(L"ThirdPersonAlly") };
    CallWith(Speaker, "SetSwitch", Side);
    return Speaker;
}

static bool PlayRobotSound(FKept& Kept, AActor* Robot, const std::string& Name)
{
    UAkAudioEvent* Event = SoundNamed(Name);
    UAresAudioComponent* Speaker = Event ? RobotSpeaker(Kept, Robot) : nullptr;
    static UFunction* Post = UAkComponent::StaticClass()->FindFunction("PostAssociatedAkEvent");
    int32 Playing = 0;
    if (Speaker && Post)
    {
        Speaker->AkAudioEvent = Event;
        alignas(16) uint8 Parms[0x40] = {};
        Speaker->ProcessEvent(Post, Parms);
        Playing = *(int32*)(Parms + 0x28);
    }
    const FVector At = Speaker ? Speaker->K2_GetComponentLocation() : FVector(0.f, 0.f, 0.f);
    AresLog("[Raze] son %s: evenement=%d banque=%s haut-parleur=%d en (%.0f %.0f %.0f), portee=%.0f, lecture=%d", Name.c_str(), (int)(Event != nullptr), Event ? NameOf(Event->RequiredBank).c_str() : "?",
        (int)(Speaker != nullptr), At.X, At.Y, At.Z, Event ? Event->MaxAttenuationRadius : 0.f, Playing);
    return Playing != 0;
}

static void StopRobotLoop(FRobotVoice& Voice)
{
    if (UObject* Speaker = Voice.Loop.Get())
        CallSimple(Speaker, "Stop");
    Voice.Playing.clear();
}

static void TickRobotSounds()
{
    const uint64 Now = GetTickCount64();
    const std::vector<FRobotCue> Cues = std::move(RobotCues);
    RobotCues.clear();
    for (const FRobotCue& Cue : Cues)
    {
        AActor* Robot = Cue.Robot.Actor();
        if (!Robot)
            continue;
        FRobotVoice* Voice = nullptr;
        for (FRobotVoice& Known : RobotVoices)
            if (Known.Robot.Object == Robot && Known.Robot.Index == Robot->Index)
                Voice = &Known;
        if (!Voice)
        {
            RobotVoices.push_back({});
            Voice = &RobotVoices.back();
            Voice->Robot = FKept(Robot);
            Voice->Since = Now;
        }
        auto Is = [&](const char* Text) { return Cue.Effect.find(Text) != std::string::npos; };
        std::string Loop;
        if (Is("_MoveNormal"))
            Loop = "Play_Clay_Boomba_SeekLoop";
        else if (Is("_MoveSpotted"))
        {
            Loop = "Play_Clay_Boomba_SpottedLoop";
            PlayRobotSound(Voice->Shots, Robot, "Play_Abil_Boomba_EnemySpottedAlert_1");
        }
        else if (Is("_Bounce"))
            PlayRobotSound(Voice->Shots, Robot, "Play_Abil_Boomba_TinTank_Move_Wall_Bounce");
        else if (Is("_Unpacking"))
            PlayRobotSound(Voice->Shots, Robot, "Play_Abil_Boomba_TinTank_Drop_Impact_Deployed");
        else if (Is("_Popup"))
        {
            StopRobotLoop(*Voice);
            PlayRobotSound(Voice->Shots, Robot, "Play_Abil_Boomba_TinTank_Pop_Up");
        }
        if (Loop.empty() || Loop == Voice->Playing)
            continue;
        StopRobotLoop(*Voice);
        Voice->Playing = Loop;
        Voice->Tries = 0;
        Voice->CheckAt = Now + 150;
        Voice->Retry = PlayRobotSound(Voice->Loop, Robot, Loop) ? 0 : Now + 400;
    }

    for (size_t i = 0; i < RobotVoices.size();)
    {
        FRobotVoice& Voice = RobotVoices[i];
        AActor* Robot = Voice.Robot.Actor();
        if (!Robot)
        {
            StopRobotLoop(Voice);
            RobotVoices.erase(RobotVoices.begin() + i);
            continue;
        }
        ++i;
        if (Voice.Retry && Now >= Voice.Retry && !Voice.Playing.empty())
        {
            Voice.Retry = 0;
            UAkAudioEvent* Event = SoundNamed(Voice.Playing);
            if (Event && Event->RequiredBank) // banque de sons pas encore chargee
            {
                const std::string Bank = Event->RequiredBank->GetName();
                const std::wstring Wide(Bank.begin(), Bank.end());
                CallWith(UAkGameplayStatics::StaticClass()->DefaultObject, "LoadBankByName", FString(Wide.c_str()));
            }
            if (!PlayRobotSound(Voice.Loop, Robot, Voice.Playing) && ++Voice.Tries < 3)
                Voice.Retry = Now + 500;
        }
        if (Voice.CheckAt && Now >= Voice.CheckAt) // celui du jeu : note son etat, puis le coupe pour ne pas doubler
        {
            Voice.CheckAt = 0;
            for (UAresAudioComponent* Other : GetObjectsOfClass<UAresAudioComponent>())
            {
                if (!Other->Outer || Other->Outer->GetName().find("FXC_Clay_E_Move") != 0 || Other->GetName().find("Default__") == 0)
                    continue;
                const FVector At = Other->K2_GetComponentLocation();
                AresLog("[Raze] son du jeu: %s evenement=%s en (%.0f %.0f %.0f), occlusion=%.2f", NameOf(Other->Outer).c_str(), NameOf(Other->AkAudioEvent).c_str(), At.X, At.Y, At.Z, Other->GetOcclusionValue());
                CallSimple(Other, "Stop");
            }
        }
        if (Now >= Voice.NextTime && Voice.Loop.Get()) // il bipe plus vite vers la fin
        {
            Voice.NextTime = Now + 250;
            struct { FString Name; float Value; int32 Time; } Left{ FString(L"TimeRemaining"), max(0.f, 10.f - (Now - Voice.Since) / 1000.f), 0 };
            CallWith(Voice.Loop.Get(), "SetRTPCValue", Left);
        }
    }
}

static void ClientRazeUnsafe()
{
    struct FSeen { FKept Actor; uint64 NextLog = 0; int Lines = 0; };
    static std::vector<FSeen> Robots;
    static std::unordered_map<UClass*, bool> Kinds;
    static uint64 NextScan = 0;
    static double Last = 0.0;
    const uint64 Now = GetTickCount64();
    const double Clock = ScanClock();
    const float DeltaTime = (float)min(0.1, (Clock - Last) / 1000.0);
    Last = Clock;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return;
    if (!RobotCues.empty() || !RobotVoices.empty())
        TickRobotSounds();
    if (Now >= NextScan)
    {
        NextScan = Now + 50;
        for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        {
            auto It = Kinds.find(Character->Class);
            if (It == Kinds.end())
                It = Kinds.emplace(Character->Class, Character->Class->GetName().find("Pawn_Clay_E_") == 0).first;
            if (!It->second || Character->bActorIsBeingDestroyed)
                continue;
            bool bKnown = false;
            for (const FSeen& Seen : Robots)
                bKnown |= Seen.Actor.Object == Character && Seen.Actor.Index == Character->Index;
            if (bKnown)
                continue;
            FSeen Fresh;
            Fresh.Actor = FKept(Character);
            Robots.push_back(Fresh);
        }
    }
    for (size_t i = 0; i < Robots.size();)
    {
        FSeen& Seen = Robots[i];
        AShooterCharacter* Robot = (AShooterCharacter*)Seen.Actor.Actor();
        if (!Robot)
        {
            Robots.erase(Robots.begin() + i);
            continue;
        }
        ++i;
        const FRepMovement& Move = Robot->ReplicatedMovement;
        const FVector At = Robot->K2_GetActorLocation();
        if (Now >= Seen.NextLog && Seen.Lines++ < 15)
        {
            Seen.NextLog = Now + 1000;
            const FVector Body = Robot->Mesh ? Robot->Mesh->K2_GetComponentLocation() : FVector(0.f, 0.f, 0.f);
            AresLog("[Raze] robot vu en (%.0f %.0f %.0f), modele (%.0f %.0f %.0f), recu (%.0f %.0f %.0f), mode=%d, support=%s", At.X, At.Y, At.Z, Body.X, Body.Y, Body.Z,
                Move.Location.X, Move.Location.Y, Move.Location.Z, Robot->CharacterMovement ? (int)Robot->CharacterMovement->MovementMode : -1, NameOf(*(UObject**)(__int64(Robot) + 0x458)).c_str());
        }
        if (Move.Location.X == 0.f && Move.Location.Y == 0.f)
            continue;
        if (UCharacterMovementComponent* Movement = Robot->CharacterMovement)
        {
            Movement->NetworkSmoothingMode = ENetworkSmoothingMode::Disabled; // sinon le modele reste decale
            Movement->SetComponentTickEnabled(false);
            Movement->Velocity = Move.LinearVelocity; // pour l'animation
            if (Distance2D(Move.LinearVelocity, FVector(0.f, 0.f, 0.f)) > 100.f)
                Movement->MovementMode = EMovementMode::MOVE_Walking; // sinon il se croit en chute
        }
        const float Part = Distance3D(At, Move.Location) > 400.f ? 1.f : 1.f - expf(-18.f * DeltaTime);
        float Turn = fmodf(Move.Rotation.Yaw - Robot->K2_GetActorRotation().Yaw, 360.f);
        Turn = Turn > 180.f ? Turn - 360.f : Turn < -180.f ? Turn + 360.f : Turn;
        const FVector To(At.X + (Move.Location.X - At.X) * Part, At.Y + (Move.Location.Y - At.Y) * Part, At.Z + (Move.Location.Z - At.Z) * Part);
        Robot->K2_SetActorLocationAndRotation(To, FRotator(0.f, Robot->K2_GetActorRotation().Yaw + Turn * Part, 0.f), false, nullptr, true);
        if (Robot->Mesh)
        {
            const FVector& Offset = Robot->Mesh->RelativeLocation;
            if (fabsf(Offset.X) + fabsf(Offset.Y) + fabsf(Offset.Z + 25.f) > 1.f) // place prevue par le jeu
            {
                FHitResult Hit{};
                Robot->Mesh->K2_SetRelativeLocation(FVector(0.f, 0.f, -25.f), false, &Hit, true);
            }
        }
    }
}

static void ClientRaze() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientRazeUnsafe))
    {
        bBroken = true;
        AresLog("[Raze] ERREUR pendant le suivi du robot, coupe");
    }
}
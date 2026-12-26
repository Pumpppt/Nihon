// Breach, inclus par Abilities.inl, apres Sarge.inl.
//
// Le jeu lance, pose et affiche les objets. Le GS fait ce que le serveur d'origine faisait :
// trouver l'autre cote du mur si le jeu ne l'a pas fait, les degats de la charge a fusion,
// les bots sonnes par la fissure et par l'ultime, et leur vol plane.

struct FThrowInfo // parametres de SetProjectileEndPoint
{
    FHitResult In, Out; // face touchee, puis face de sortie (tracee depuis l'autre cote)
    float Charge = 0.f, Distance = 0.f;
    FVector Angle = FVector(0.f, 0.f, 0.f);
};
static_assert(sizeof(FThrowInfo) == 0x134, "FThrowInfo");
struct FBlastInfo { FHitResult In, Out; float Charge = 0.f; }; // parametres de SetBlastInfo
static_assert(sizeof(FBlastInfo) == 0x124, "FBlastInfo");

struct FBreachObject
{
    FKept Actor;
    char Kind = 0; // Q flash en vol, P charge en vol, B charge posee, E fissure, X ultime
    uint64 Born = 0, ArriveAt = 0, StopAt = 0;
    int Step = 0;
    bool bInfo = false, bDone = false;
    FThrowInfo Info{};
    std::vector<int> Seen; // bots deja touches
};
static std::vector<FBreachObject> BreachObjects;
static std::vector<FSovaEvent> BreachEvents;

struct FBreach
{
    uint64 ScanUntil = 0, FastUntil = 0;
    uint64 ChargeFrom = 0;
    float Charge = 0.f;          // fissure, de 0 a 1
    uint64 CheckAt = 0, CheckFrom = 0;
    bool bCheckUltimate = false;
    FVector CastAt;
    float CastYaw = 0.f;
    uint64 FireSince = 0, NextForce = 0;
    int Charges = -1;
    uint64 RechargeAt = 0, NextCharge = 0;
    std::unordered_map<UObject*, uint64> StuckSince;
    uint64 NextStuck = 0;
};
static std::unordered_map<AShooterPlayerController*, FBreach> Breaches;

static bool IsBreach(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Breach") == 0; }
static const char* const BreachParts[4] = { "Ability_Breach_4", "Ability_Breach_Q", "Ability_Breach_E", "Ability_Breach_X" };

static void OnBreachState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!BreachEvents.empty() && BreachEvents.back().Item.Object == Ability && BreachEvents.back().State == Name && Now - BreachEvents.back().At < 60)
        return;
    if (BreachEvents.size() < 100)
        BreachEvents.push_back({ FKept(Ability), Name, Now });
}

// --- L'autre cote du mur ---------------------------------------------------------------------
static bool TraceWall(const FVector& From, const FVector& To, AActor* Extra, FHitResult& Hit)
{
    TArray<AActor*> Ignored;
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC->CachedShooterCharacter)
            Ignored.Add(PC->CachedShooterCharacter);
    for (FBot& Bot : Bots)
        if (Bot.Pawn)
            Ignored.Add(Bot.Pawn);
    if (Extra)
        Ignored.Add(Extra);
    Hit = FHitResult{};
    return UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), From, To, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f);
}

static bool FindWall(AShooterPlayerController* PC, AActor* Projectile, FThrowInfo& Out)
{
    const FVector Body = PC->CachedShooterCharacter->K2_GetActorLocation(), Eye(Body.X, Body.Y, Body.Z + 64.f);
    const FVector Way = LookOf(PC->GetControlRotation());
    auto Along = [&](const FVector& From, float Length) { return FVector(From.X + Way.X * Length, From.Y + Way.Y * Length, From.Z + Way.Z * Length); };
    if (!TraceWall(Eye, Along(Eye, 3500.f), Projectile, Out.In))
    {
        AresLog("[Breach] pas de mur devant (vue %.0f/%.0f)", PC->GetControlRotation().Pitch, PC->GetControlRotation().Yaw);
        return false;
    }
    const FVector Wall(Out.In.ImpactPoint.X, Out.In.ImpactPoint.Y, Out.In.ImpactPoint.Z);
    // On avance dans le mur ; a l'air libre, une trace vers l'arriere touche la face de sortie.
    for (float Depth = 20.f; Depth <= 1000.f; Depth += 20.f)
        if (TraceWall(Along(Wall, Depth), Along(Wall, 1.f), Projectile, Out.Out) && !Out.Out.bStartPenetrating && Out.Out.Distance > 0.5f)
        {
            AresLog("[Breach] mur a %.0f, epaisseur %.0f", Distance3D(Eye, Wall), Distance3D(Wall, FVector(Out.Out.ImpactPoint.X, Out.Out.ImpactPoint.Y, Out.Out.ImpactPoint.Z)));
            return true;
        }
    AresLog("[Breach] mur a %.0f, trop epais ou sans autre face", Distance3D(Eye, Wall));
    return false;
}

static FVector PointOf(const FHitResult& Hit) { return FVector(Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z); }
static FVector OutwardOf(const FHitResult& Exit) // direction de sortie du mur
{
    const FVector Way(Exit.TraceStart.X - Exit.TraceEnd.X, Exit.TraceStart.Y - Exit.TraceEnd.Y, Exit.TraceStart.Z - Exit.TraceEnd.Z);
    const float Length = max(0.01f, sqrtf(Way.X * Way.X + Way.Y * Way.Y + Way.Z * Way.Z));
    return FVector(Way.X / Length, Way.Y / Length, Way.Z / Length);
}
static bool HasWall(const FHitResult* Hit) { return Hit && Hit->bBlockingHit && IsSane(PointOf(*Hit)); }

// --- Objets ----------------------------------------------------------------------------------
static AShooterCharacter* AnyBreach(const FVector& Near) { return ThrowerOf("_Breach_", Near); }

static AActor* SpawnForBreach(const char* ClassName, const FVector& At, const FRotator& Facing, AShooterCharacter* Body)
{
    UClass* Class = ClassNamed(ClassName);
    AActor* Actor = Class ? SpawnActorUnfinished<AActor>(Class, At, Facing) : nullptr;
    AresLog("[Breach] %s cree par le GS: %d", ClassName, (int)(Actor != nullptr));
    if (!Actor)
        return nullptr;
    Actor->Instigator = Body;
    Actor->bAlwaysRelevant = true;
    FinishSpawnActor(Actor, At, Facing);
    Actor->SetReplicates(true);
    return Actor;
}

static void AddBreachObject(AActor* Actor, char Kind)
{
    for (const FBreachObject& Known : BreachObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FBreachObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.Born = GetTickCount64();
    const FVector At = Actor->K2_GetActorLocation();
    if (!KilljoyOf(Actor))
        Actor->Instigator = AnyBreach(At);
    if (Kind == 'B' || Kind == 'E' || Kind == 'X')
    {
        Actor->bAlwaysRelevant = true;
        Actor->ForceNetUpdate();
    }
    AresLog("[Breach] %c %s en (%.0f %.0f %.0f), lanceur=%s", Kind, Actor->GetName().c_str(), At.X, At.Y, At.Z, NameOf(Actor->Instigator).c_str());
    BreachObjects.push_back(Fresh);
}

static void FindBreachObjects(bool bFast)
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next && !bFast)
        return;
    Next = GetTickCount64() + 60;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [&](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("Projectile_Breach_Q_") == 0 ? 'Q' : Class.find("Projectile_Breach_4_") == 0 ? 'P'
                : Class.find("GameObject_Breach_4_") == 0 ? 'B' : Class.find("GameObject_Breach_E_") == 0 ? 'E'
                : Class.find("GameObject_Breach_X_") == 0 ? 'X' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddBreachObject(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
}

// Un bot sonne vise mal, avance lentement et titube (Bots.inl). bFling : projete en l'air.
static void StunBot(FBot& Bot, float Seconds, bool bFling)
{
    const uint64 Now = GetTickCount64();
    Bot.DazedUntil = max(Bot.DazedUntil, Now + (uint64)(Seconds * 1000.f));
    StopFire(Bot);
    Bot.NextShot = max(Bot.NextShot, Now + (uint64)Random(500.f, 900.f));
    if (!bFling)
        return;
    if (Defuse.Start && Defuse.Character == Bot.Pawn)
        CancelUse(Defuse, "desamorcage", "projete en l'air");
    if (BotPlant.Start && BotPlant.Character == Bot.Pawn)
        CancelUse(BotPlant, "pose du bot", "projete en l'air");
    if (Bot.FlungAt)
        return;
    const FVector Body = Bot.Pawn->K2_GetActorLocation();
    float Height = 0.f;
    for (float Try : { 200.f, 120.f, 60.f }) // plafond bas : il monte moins haut
        if (Height == 0.f && IsClear(Body, FVector(Body.X, Body.Y, Body.Z + Try + Bot.HalfHeight), Bot.Pawn, nullptr))
            Height = Try;
    if (Height == 0.f)
        return;
    Bot.FlungAt = Now;
    Bot.FlungSpeed = sqrtf(2.f * kFlungGravity * Height);
    Bot.FlungFrom = FVector(Body.X, Body.Y, Body.Z - Bot.HalfHeight - 2.f);
}

// Position dans le repere d'un objet pose a plat : X devant, Y sur le cote.
static FVector LocalTo(const FVector& Origin, float Yaw, const FVector& At)
{
    const float C = cosf(Yaw * 0.01745329f), S = sinf(Yaw * 0.01745329f), X = At.X - Origin.X, Y = At.Y - Origin.Y;
    return FVector(X * C + Y * S, Y * C - X * S, At.Z - Origin.Z);
}

static int StunBox(FBreachObject& Object, const FVector& Center, float Yaw, const FVector& Half, float Seconds, bool bFling)
{
    int Hits = 0;
    if (!ShotsCount())
        return 0;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead || std::find(Object.Seen.begin(), Object.Seen.end(), Bot.Index) != Object.Seen.end())
            continue;
        const FVector Local = LocalTo(Center, Yaw, Bot.Pawn->K2_GetActorLocation());
        if (fabsf(Local.X) > Half.X + 30.f || fabsf(Local.Y) > Half.Y + 30.f || fabsf(Local.Z) > Half.Z + 80.f)
            continue;
        Object.Seen.push_back(Bot.Index);
        ++Hits;
        StunBot(Bot, Seconds, bFling);
        AresLog("[Breach] bot %d sonne %.0f s%s", Bot.Index, Seconds, bFling ? ", projete en l'air" : "");
    }
    return Hits;
}

// --- Flash et charge a fusion en vol ---------------------------------------------------------
static bool TickBreachThrow(FBreachObject& Object, AActor* Actor)
{
    const uint64 Now = GetTickCount64();
    const bool bFlash = Object.Kind == 'Q';
    if (Actor && !Object.bInfo)
    {
        const FHitResult* In = ValueOf<FHitResult>(Actor, "EntranceResults");
        const FHitResult* Out = ValueOf<FHitResult>(Actor, "ExitResults");
        const bool bGame = HasWall(In) && HasWall(Out);
        if (bGame)
        {
            Object.Info.In = *In;
            Object.Info.Out = *Out;
        }
        else
        {
            AShooterPlayerController* PC = PlayerOf(KilljoyOf(Actor));
            FThrowInfo Info{};
            if (!PC || !FindWall(PC, Actor, Info))
            {
                if (Now - Object.Born < 200)
                    return true; // on reessaie un peu
                AresLog("[Breach] %s sans mur: retire", Actor->GetName().c_str());
                Actor->K2_DestroyActor();
                return false;
            }
            Object.Info = Info;
            CallWith(Actor, "SetProjectileEndPoint", Info);
            Actor->ForceNetUpdate();
        }
        Object.bInfo = true;
        const FVector Goal = PointOf(bFlash ? Object.Info.Out : Object.Info.In), At = Actor->K2_GetActorLocation();
        Object.ArriveAt = Now + (uint64)(Distance3D(At, Goal) / 2.5f) + 250;
        AresLog("[Breach] trajet donne par %s: entree (%.0f %.0f %.0f), sortie (%.0f %.0f %.0f)", bGame ? "le jeu" : "le GS", PointOf(Object.Info.In).X, PointOf(Object.Info.In).Y, PointOf(Object.Info.In).Z,
            PointOf(Object.Info.Out).X, PointOf(Object.Info.Out).Y, PointOf(Object.Info.Out).Z);
    }
    if (!Object.bInfo)
        return Actor != nullptr;

    if (Actor && !Object.StopAt && IsSet(Actor, "ProjectileMoving") && Now >= Object.ArriveAt)
    {
        if (Object.Step >= 3)
        {
            Object.StopAt = Now;
            AresLog("[Breach] %s ne s'arrete pas", Actor->GetName().c_str());
        }
        else // bloque en route : le blueprint l'arrete des qu'il a parcouru la distance
        {
            ++Object.Step;
            Object.ArriveAt = Now + 150;
            const FVector Goal = PointOf(bFlash ? Object.Info.Out : Object.Info.In), Way = OutwardOf(Object.Info.Out);
            const FVector Past(Goal.X + Way.X * 60.f, Goal.Y + Way.Y * 60.f, Goal.Z + Way.Z * 60.f);
            const FVector At = Actor->K2_GetActorLocation();
            AresLog("[Breach] %s en retard en (%.0f %.0f %.0f), place par le GS", Actor->GetName().c_str(), At.X, At.Y, At.Z);
            Actor->K2_SetActorLocation(Past, false, nullptr, true);
        }
    }
    if (!Object.StopAt && (!Actor || !IsSet(Actor, "ProjectileMoving")))
        Object.StopAt = Now;
    if (!Object.StopAt)
        return true;

    const uint64 Since = Now - Object.StopAt;
    if (bFlash)
    {
        if (!Actor)
            return false;
        if (!Object.bDone && Since >= 100)
        {
            Object.bDone = true;
            bool bTimed = false;
            for (const FSyncedTimer& Entry : SyncedTimers)
                bTimed |= Entry.Owner.Object == Actor;
            AresLog("[Breach] flash arme par %s", bTimed ? "le jeu" : "le GS");
            if (UObject* Timer = bTimed ? nullptr : ReadIf(Actor, "SyncedTimer"))
                CallSimple(Timer, "AuthStartTimer");
        }
        if (Since < 1200)
            return true;
        const FVector Goal = PointOf(Object.Info.Out), Way = OutwardOf(Object.Info.Out);
        AresLog("[Breach] flash declenchee par le GS");
        FlashFrom(FVector(Goal.X + Way.X * 25.f, Goal.Y + Way.Y * 25.f, Goal.Z + Way.Z * 25.f), Actor, 1.5f);
        Actor->K2_DestroyActor();
        return false;
    }
    if (Since < 250)
        return true;
    for (const FBreachObject& Other : BreachObjects)
        if (Other.Kind == 'B' && Other.Born >= Object.Born)
            return false;
    const FVector Goal = PointOf(Object.Info.In);
    if (AActor* Blast = SpawnForBreach("GameObject_Breach_4_FusionBlast_C", Goal, FRotator(), AnyBreach(Goal)))
    {
        FBlastInfo Info{ Object.Info.In, Object.Info.Out, 0.f };
        CallWith(Blast, "SetBlastInfo", Info);
        AddBreachObject(Blast, 'B');
    }
    return false;
}

// Cylindre de 5 m de diametre et 10 m de long, devant la face de sortie.
static void FusionBlast(FBreachObject& Object, AActor* Actor)
{
    const FHitResult* Hit = ValueOf<FHitResult>(Actor, "ExitResults");
    if (!HasWall(Hit))
    {
        AresLog("[Breach] charge a fusion: face de sortie inconnue");
        return;
    }
    if (!ShotsCount())
        return;
    const FVector Exit = PointOf(*Hit), Way = OutwardOf(*Hit);
    auto DamageAt = [&](const FVector& At) {
        const float X = At.X - Exit.X, Y = At.Y - Exit.Y, Z = At.Z - Exit.Z, Along = X * Way.X + Y * Way.Y + Z * Way.Z;
        const float Side = sqrtf(max(0.f, X * X + Y * Y + Z * Z - Along * Along));
        if (Along < -40.f || Along > 1030.f || Side > 295.f)
            return 0.f;
        const float Distance = sqrtf(X * X + Y * Y + Z * Z);
        return Distance >= 800.f ? 60.f : floorf(60.f + 175.f * (1.f - Distance / 800.f));
    };
    AShooterCharacter* Thrower = KilljoyOf(Actor);
    AShooterPlayerController* Killer = PlayerOf(Thrower);
    AAresEquippable* Item = Thrower ? FindAbility(Thrower, "Ability_Breach_4") : nullptr;
    int Hits = 0;
    for (FBot& Bot : Bots)
    {
        const float Damage = Bot.Pawn && !Bot.bDead ? DamageAt(Bot.Pawn->K2_GetActorLocation()) : 0.f;
        if (Damage <= 0.f)
            continue;
        ++Hits;
        HitBot(Bot, Killer, Item, Damage, false, Bot.Pawn->K2_GetActorLocation(), Way);
        if (!Bot.bDead)
            Bot.NextGoal = 0;
    }
    for (AShooterPlayerController* PC : GetPlayers()) // Breach se blesse aussi avec sa charge
    {
        const float Damage = IsPlayerDead(PC) ? 0.f : DamageAt(PC->CachedShooterCharacter->K2_GetActorLocation());
        if (Damage > 0.f && Hurt(PC->CachedShooterCharacter, Damage, true))
            KillPlayer(PC, "la charge a fusion");
    }
    AresLog("[Breach] charge a fusion en (%.0f %.0f %.0f): %d bot(s) touche(s)", Exit.X, Exit.Y, Exit.Z, Hits);
}

static float FissureCharge(AActor* Actor)
{
    for (const auto& Pair : Breaches)
        if (Pair.first->CachedShooterCharacter == KilljoyOf(Actor))
            return Pair.second.Charge;
    return 0.f;
}

static bool TickBreachObject(FBreachObject& Object) // faux : a oublier
{
    const uint64 Now = GetTickCount64(), Age = Now - Object.Born;
    AActor* Actor = Object.Actor.Actor();
    if (Object.Kind == 'Q' || Object.Kind == 'P')
        return Age < 6000 && TickBreachThrow(Object, Actor);
    if (!Actor)
        return false;
    if (Age > (Object.Kind == 'X' ? 9000ull : Object.Kind == 'E' ? 8000ull : 5500ull))
    {
        AresLog("[Breach] %c retire par le GS", Object.Kind);
        Actor->K2_DestroyActor();
        return false;
    }
    const FVector At = Actor->K2_GetActorLocation();
    const float Yaw = Actor->K2_GetActorRotation().Yaw;
    if (Object.Kind == 'B')
    {
        if (!Object.bDone && Age >= 2200)
        {
            Object.bDone = true;
            FusionBlast(Object, Actor);
        }
        return true;
    }
    if (Object.Kind == 'E')
    {
        const FVector* Scale = ValueOf<FVector>(Actor, "DesiredLineScale");
        const FVector* Offset = ValueOf<FVector>(Actor, "DesiredLineOffset");
        if (Object.Step == 0 && Age >= 120)
        {
            Object.Step = 1;
            const float Charge = FissureCharge(Actor);
            const float* Real = ValueOf<float>(Actor, "ChargePercentage");
            const bool bGame = Scale && Scale->X > 1.f;
            AresLog("[Breach] fissure: longueur %.0f donnee par %s, charge %.2f (mesuree %.2f)", (Scale ? Scale->X : 0.f) * 100.f, bGame ? "le jeu" : "le GS", Real ? *Real : -1.f, Charge);
            if (!bGame)
                CallWith(Actor, "SetSizeFromCharge", Charge);
        }
        if (!Object.bDone && Age >= 1300)
        {
            Object.bDone = true;
            const float Part = FissureCharge(Actor) + 0.2f;
            const bool bGame = Scale && Offset && Scale->X > 1.f && Scale->X < 100.f;
            const float Half = bGame ? Scale->X * 50.f : 2000.f * Part, Middle = bGame ? Offset->X : 2080.f * Part;
            const FVector Center(At.X + cosf(Yaw * 0.01745329f) * Middle, At.Y + sinf(Yaw * 0.01745329f) * Middle, At.Z);
            AresLog("[Breach] la fissure eclate, %.0f de long: %d bot(s) touche(s)", Half * 2.f, StunBox(Object, Center, Yaw, FVector(Half, 300.f, 900.f), 3.f, false));
        }
        return true;
    }
    // Ultime : huit bandes de plus en plus larges, l'une apres l'autre.
    while (Object.Step < 8 && Age >= 555ull + 255ull * Object.Step)
    {
        static const float Widths[8] = { 12.f, 13.f, 14.f, 15.f, 17.f, 19.f, 21.f, 23.f };
        const int Zone = Object.Step++;
        const float Ahead = 200.f + 400.f * Zone;
        FVector Center(At.X + cosf(Yaw * 0.01745329f) * Ahead, At.Y + sinf(Yaw * 0.01745329f) * Ahead, At.Z);
        UObject* Found = ReadIf(Actor, ("Zone" + std::to_string(Zone + 1)).c_str());
        if (USceneComponent* Part = Found ? Found->Cast<USceneComponent>() : nullptr)
        {
            const FVector Real = Part->K2_GetComponentLocation();
            if (IsSane(Real) && Distance2D(Real, At) < 5000.f && Distance2D(Real, At) > 50.f)
                Center = Real;
        }
        const int Hits = StunBox(Object, Center, Yaw, FVector(200.f, Widths[Zone] * 50.f, 900.f), 6.f, true);
        if (Zone == 0 || Hits)
            AresLog("[Breach] ultime, bande %d en (%.0f %.0f %.0f): %d bot(s) touche(s)", Zone + 1, Center.X, Center.Y, Center.Z, Hits);
    }
    return true;
}

static void TickBreachObjects()
{
    for (size_t i = 0; i < BreachObjects.size();)
    {
        FBreachObject Object = BreachObjects[i]; // copie : un appel du jeu peut agrandir la liste
        if (TickBreachObject(Object))
            BreachObjects[i++] = Object;
        else
            BreachObjects.erase(BreachObjects.begin() + i);
    }
}

// --- Joueur ----------------------------------------------------------------------------------
static void CheckBreachCast(AShooterPlayerController* PC, FBreach& Breach) // apres la creation par le jeu
{
    const char Kind = Breach.bCheckUltimate ? 'X' : 'E';
    for (const FBreachObject& Object : BreachObjects)
        if (Object.Kind == Kind && Object.Born + 200 >= Breach.CheckFrom)
            return;
    AActor* Actor = SpawnForBreach(Breach.bCheckUltimate ? "GameObject_Breach_X_Shockwave_C" : "GameObject_Breach_E_SweetSpotFissure_C", Breach.CastAt, FRotator(0.f, Breach.CastYaw, 0.f), PC->CachedShooterCharacter);
    if (!Actor)
        return;
    if (!Breach.bCheckUltimate)
        CallWith(Actor, "SetSizeFromCharge", Breach.Charge);
    AddBreachObject(Actor, Kind);
}

// Clic en visant un mur : si l'exe n'enchaine pas chez le serveur, on le fait.
static void TickBreachAim(AShooterPlayerController* PC, FBreach& Breach)
{
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    AAresEquippable* Item = Body->Inventory ? Body->Inventory->CurrentEquippable : nullptr;
    UStateComponent* State = Item && Item->GetName().find("Ability_Breach_") == 0 ? CurrentState(Item) : nullptr;
    const uint64 Now = GetTickCount64();
    if (!State || State->GetName().find("WallPenetrationTargeting") == std::string::npos || !IsKeyDown(GetInput(Body), 0x204)) // tir
    {
        Breach.FireSince = 0;
        return;
    }
    if (!Breach.FireSince)
        Breach.FireSince = Now;
    if (Now - Breach.FireSince < 180 || Now < Breach.NextForce)
        return;
    Breach.NextForce = Now + 600;
    FThrowInfo Info{};
    UObject* Next = ReadIf(Item, "ConsumeResourcesState");
    if (!Next || !State->IsA(UScriptStateComponent::StaticClass()) || !FindWall(PC, nullptr, Info))
        return;
    AresLog("[Breach] %s ne part pas: tir force par le GS", Item->GetName().c_str());
    ((UScriptStateComponent*)State)->GoToState((UStateComponent*)Next, 0.f);
}

static void TickBreachRecharge(AShooterCharacter* Body, FBreach& Breach) // fissure : 35 s
{
    const uint64 Now = GetTickCount64();
    if (Now < Breach.NextCharge)
        return;
    Breach.NextCharge = Now + 250;
    UResourceComponent* Charge = ChargesOf(FindAbility(Body, "Ability_Breach_E"));
    if (!Charge)
        return;
    const int Have = Charge->AuthResourceAmount;
    if (Have != Breach.Charges)
        AresLog("[Breach] fissure: %d charge(s)", Have);
    if (Have != Breach.Charges || Have > 0)
        Breach.RechargeAt = Now + 36500; // 35 s, plus la marge laissee au minuteur du jeu
    else if (Now >= Breach.RechargeAt && GetGameState()->Phase == EAresGamePhase::InRound)
    {
        SetCharges(Charge, 1);
        AresLog("[Breach] fissure rendue par le GS");
    }
    Breach.Charges = Have;
}

static void OnBreachEvent(AShooterPlayerController* PC, AAresEquippable* Item, const FSovaEvent& Event)
{
    FBreach& Breach = Breaches[PC];
    const std::string Name = Item->GetName();
    const bool bUltimate = Name.find("Ability_Breach_X") == 0, bFissure = Name.find("Ability_Breach_E") == 0;
    static int Lines = 0;
    if (Lines++ < 300)
        AresLog("[Breach] %s -> %s", Name.c_str(), Event.State.c_str());
    if (Event.State != "InactiveState")
        Breach.ScanUntil = max(Breach.ScanUntil, Event.At + 8000);
    if (Event.State.find("ProjectileThrowState") == 0)
        Breach.FastUntil = Event.At + 700;
    if (bFissure && Event.State == "StateComponent_Charge")
        Breach.ChargeFrom = Event.At;
    else if (bFissure && Breach.ChargeFrom)
    {
        Breach.Charge = min(1.f, (Event.At - Breach.ChargeFrom) / 2000.f);
        Breach.ChargeFrom = 0;
    }
    if ((bFissure || bUltimate) && Event.State == "SpawnActorState")
    {
        AShooterCharacter* Body = PC->CachedShooterCharacter;
        Breach.bCheckUltimate = bUltimate;
        Breach.CheckFrom = Event.At;
        Breach.CheckAt = Event.At + 350;
        Breach.CastAt = Body->K2_GetActorLocation();
        Breach.CastYaw = Body->K2_GetActorRotation().Yaw;
    }
    if (bUltimate && Event.State == "ConsumeResourcesState")
        SpendKilljoyUltimate(PC);
}

static void LandFallenBots(bool bAll) // tue en plein vol : son corps revient au sol
{
    for (FBot& Bot : Bots)
        if (Bot.FlungAt && (bAll || Bot.bDead))
        {
            Bot.FlungAt = 0;
            if (Bot.Pawn)
                Bot.Pawn->K2_SetActorLocation(FVector(Bot.FlungFrom.X, Bot.FlungFrom.Y, Bot.FlungFrom.Z + Bot.HalfHeight + 2.f), false, nullptr, true);
        }
}

static void TickBreach()
{
    const std::vector<FSovaEvent> Events = std::move(BreachEvents);
    BreachEvents.clear();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (const FSovaEvent& Event : Events)
    {
        UObject* Found = Event.Item.Get();
        AAresEquippable* Item = Found ? Found->Cast<AAresEquippable>() : nullptr;
        for (AShooterPlayerController* PC : Players)
            if (Item && OwnsItem(PC->CachedShooterCharacter, Item))
                OnBreachEvent(PC, Item, Event);
    }
    for (auto It = Breaches.begin(); It != Breaches.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Breaches.erase(It) : std::next(It);

    LandFallenBots(false);
    bool bScan = false, bFast = false;
    for (AShooterPlayerController* PC : Players)
        if (IsBreach(PC->CachedShooterCharacter))
        {
            bScan |= GetTickCount64() < Breaches[PC].ScanUntil;
            bFast |= GetTickCount64() < Breaches[PC].FastUntil;
        }
    if (bScan)
        FindBreachObjects(bFast);
    if (!BreachObjects.empty())
        TickBreachObjects();
    for (AShooterPlayerController* PC : Players)
    {
        if (!IsBreach(PC->CachedShooterCharacter))
            continue;
        FBreach& Breach = Breaches[PC];
        if (Breach.CheckAt && GetTickCount64() >= Breach.CheckAt)
        {
            Breach.CheckAt = 0;
            CheckBreachCast(PC, Breach);
        }
        TickBreachRecharge(PC->CachedShooterCharacter, Breach);
        if (IsPlayerDead(PC))
            continue;
        TickBreachAim(PC, Breach);
        TickRest(PC->CachedShooterCharacter, BreachParts, Breach.StuckSince, Breach.NextStuck);
    }
}

static void ResetBreach(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FBreachObject> Old = std::move(BreachObjects);
    BreachObjects.clear();
    BreachEvents.clear();
    if (bNewRound)
        for (const FBreachObject& Object : Old)
            if (AActor* Actor = Object.Actor.Actor())
                Actor->K2_DestroyActor();
    for (FBot& Bot : Bots)
        Bot.FlungAt = 0;
    Breaches.clear();
}

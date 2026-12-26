// Inclus par MatchFlow.cpp, apres Extras.inl : sorts des agents.
//
// Le code serveur de plusieurs fonctions natives est vide dans cet exe. On les complete a
// leur point d'entree (UFunction::ExecFunction), donc pour tous les blueprints :
//   SpawnGameObject     rend toujours None : ni mur, ni objet de sort
//   AuthStartTimer      ne demarre rien : les projectiles a minuteur restent figes
//   CreateAndApplyBuff  suivi seulement, pour l'aveuglement
// Les degats et les soins des zones sont calcules ici, comme ceux des armes.

static UObject* ReadObject(UObject* Object, const char* Name); // MatchFlow.cpp

struct FKept // objet garde d'une image a l'autre, s'il existe encore
{
    UObject* Object = nullptr;
    int Index = -1;
    FKept() = default;
    FKept(UObject* From) : Object(From), Index(From ? From->Index : -1) {}
    UObject* Get() const { return Object && UObject::GObjects->GetByIndex(Index) == Object ? Object : nullptr; }
    AActor* Actor() const
    {
        UObject* Found = Get();
        AActor* Result = Found ? Found->Cast<AActor>() : nullptr;
        return Result && !Result->bActorIsBeingDestroyed ? Result : nullptr;
    }
};

// Les projectiles et zones n'ont pas d'Instigator ici : le lanceur est le joueur dont
// l'agent porte le nom contenu dans la classe (Phoenix_PC_C -> Projectile_Phoenix_...).
static AShooterCharacter* ThrowerOf(const std::string& Name, const FVector& Near)
{
    AShooterCharacter* Best = nullptr;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        const std::string Agent = Character->Class->GetName();
        if (Name.find("_" + Agent.substr(0, Agent.find('_')) + "_") == std::string::npos)
            continue;
        if (!Best || Distance2D(Character->K2_GetActorLocation(), Near) < Distance2D(Best->K2_GetActorLocation(), Near))
            Best = Character;
    }
    return Best;
}

// --- Lecture des parametres d'un appel de blueprint ----------------------------------------
static void OnZoneCreated(AActor* Zone);

static void StepParam(void* Stack, void* Out) // FFrame::Step
{
    ((void (*)(void*, void*, void*))(ImageBase + 0x2487C90))(Stack, *(void**)(__int64(Stack) + 0x18), Out);
}
static uint8*& CodeOf(void* Stack) { return *(uint8**)(__int64(Stack) + 0x20); }

struct FSpawnParams
{
    alignas(16) uint8 Transform[0x30];
    UObject* World;
    UClass* Class;
    UObject* Pawn;
    UObject* Owner;
    uint32 bColliding;
};

static bool ReadSpawnParams(void* Stack, FSpawnParams* Out)
{
    __try
    {
        StepParam(Stack, &Out->World);
        StepParam(Stack, &Out->Class);
        StepParam(Stack, Out->Transform);
        StepParam(Stack, &Out->bColliding);
        StepParam(Stack, &Out->Pawn);
        StepParam(Stack, &Out->Owner);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

struct FBuffParams
{
    UClass* Class;
    UObject* Causer;
    UObject* Pawn;
    float Level;
    uint32 bDead;
};

static bool ReadBuffParams(void* Stack, FBuffParams* Out)
{
    __try
    {
        StepParam(Stack, &Out->Class);
        StepParam(Stack, &Out->Causer);
        StepParam(Stack, &Out->Pawn);
        StepParam(Stack, &Out->Level);
        StepParam(Stack, &Out->bDead);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// --- Murs -----------------------------------------------------------------------------------
struct FWallZone
{
    FKept Actor;
    FKept Owner;
    uint64 Born = 0;
    bool bHeals = false;
    std::vector<FVector> Points;
};
static std::vector<FWallZone> Walls;

static void ReadWallPoints(FWallZone& Wall, AActor* Actor)
{
    UProperty* Property = FindProperty(Actor, "AnchorLocations");
    if (!Property || Property->Class->GetName() != "ArrayProperty")
        return;
    const int Size = ((UArrayProperty*)Property)->InnerProperty->ElementSize;
    const uint8* Array = (uint8*)(__int64(Actor) + Property->Offset);
    const uint8* Data = *(const uint8* const*)Array;
    const int Count = *(const int*)(Array + 8);
    if (!Data || Count <= (int)Wall.Points.size() || Count > 500 || (Size != 0x0C && Size != 0x30))
        return;
    Wall.Points.clear();
    for (int i = 0; i < Count; i++)
        Wall.Points.push_back(*(const FVector*)(Data + i * Size + (Size == 0x30 ? 0x10 : 0)));
}

static bool WallIsUp(const FWallZone& Wall)
{
    const uint64 Age = GetTickCount64() - Wall.Born;
    return Wall.Points.size() > 1 && Age > 900 && Age < 9000;
}

static bool IsBehindWall(const FVector& From, const FVector& To) // Bots.inl
{
    auto Side = [](const FVector& A, const FVector& B, const FVector& C) { return (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X); };
    for (const FWallZone& Wall : Walls)
    {
        if (!WallIsUp(Wall))
            continue;
        for (size_t i = 1; i < Wall.Points.size(); i++)
        {
            const FVector &A = Wall.Points[i - 1], &B = Wall.Points[i];
            if (Distance2D(A, B) < 600.f && Side(From, To, A) * Side(From, To, B) < 0.f && Side(A, B, From) * Side(A, B, To) < 0.f)
                return true;
        }
    }
    return false;
}

static float WallDistance(const FWallZone& Wall, const FVector& At)
{
    float Best = 1.e9f;
    for (size_t i = 1; i < Wall.Points.size(); i++)
    {
        const FVector &A = Wall.Points[i - 1], &B = Wall.Points[i];
        if (Distance2D(A, B) > 600.f || fabsf(At.Z - A.Z) > 500.f)
            continue;
        const float X = B.X - A.X, Y = B.Y - A.Y;
        const float Part = max(0.f, min(1.f, ((At.X - A.X) * X + (At.Y - A.Y) * Y) / max(1.f, X * X + Y * Y)));
        Best = min(Best, Distance2D(At, FVector(A.X + X * Part, A.Y + Y * Part, A.Z)));
    }
    return Best;
}

// --- SpawnGameObject -------------------------------------------------------------------------
static UFunction::FNativeFuncPtr SpawnGameObjectOG;
static void SpawnGameObjectFixed(void* Context, void* Stack, void* Result)
{
    uint8* Start = CodeOf(Stack);
    SpawnGameObjectOG(Context, Stack, Result);
    if (!Start || !Result || *(UObject**)Result)
        return;

    uint8* End = CodeOf(Stack);
    FSpawnParams In{};
    CodeOf(Stack) = Start; // on relit les memes parametres
    const bool bRead = ReadSpawnParams(Stack, &In);
    CodeOf(Stack) = End;
    if (!bRead || !In.Class)
    {
        AresLog("[Sorts] SpawnGameObject: parametres illisibles");
        return;
    }
    FVector Location, Scale;
    FRotator Rotation;
    UKismetMathLibrary::BreakTransform(*(FTransform*)In.Transform, &Location, &Rotation, &Scale);
    AActor* Owner = In.Owner ? In.Owner->Cast<AActor>() : nullptr;
    AActor* Actor = SpawnActorUnfinished<AActor>(In.Class, Location, Rotation, Owner);
    if (!Actor)
    {
        AresLog("[Sorts] SpawnGameObject: ECHEC pour %s", In.Class->GetName().c_str());
        return;
    }
    Actor->Instigator = In.Pawn ? In.Pawn->Cast<APawn>() : nullptr;
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(In.Class->GetName(), Location);
    Actor->bAlwaysRelevant = true;
    FinishSpawnActor(Actor, Location, Rotation);
    Actor->SetReplicates(true);
    *(UObject**)Result = Actor;
    AresLog("[Sorts] objet cree: %s en (%.0f %.0f %.0f)", Actor->GetName().c_str(), Location.X, Location.Y, Location.Z);

    OnZoneCreated(Actor);
    if (FindProperty(Actor, "AnchorLocations") && Actor->GetName().find("Pandemic") == std::string::npos) // Viper.inl
    {
        FWallZone Wall;
        Wall.Actor = FKept(Actor);
        Wall.Owner = FKept(Actor->Instigator);
        Wall.Born = GetTickCount64();
        Wall.bHeals = Actor->GetName().find("Phoenix") != std::string::npos;
        Walls.push_back(Wall);
    }
}

// --- Minuteurs synchronises -------------------------------------------------------------------
// Le client joue mouvement, effets et explosion d'apres son propre minuteur : il attend
// seulement l'heure de fin, envoyee par MulticastSetNetExpireTime.
struct FFlight // projectile dont la trajectoire native est vide
{
    FVector At, Direction, Up;
    float Speed = 2000.f, Time = 0.f, Side = -1.f;
    UCurveFloat* SpeedCurve = nullptr;
    UCurveFloat* AngleCurve = nullptr;
    bool bBlocked = false;
};
struct FSyncedTimer
{
    FKept Timer, Owner;
    uint64 At = 0;
    float Duration = 0.f;
    bool bStarted = false, bFlies = false;
    FFlight Flight;
};
static std::vector<FSyncedTimer> SyncedTimers;


static UFunction::FNativeFuncPtr AuthStartTimerOG;
static void AuthStartTimerFixed(void* Context, void* Stack, void* Result)
{
    AuthStartTimerOG(Context, Stack, Result);
    USyncedTimerComponent* Timer = (USyncedTimerComponent*)Context;
    if (!Timer || Timer->NetExpireTime > 0.f)
        return;
    AActor* Owner = Timer->GetOwner();
    if (!Owner)
        return;
    if (!Owner->Instigator)
        Owner->Instigator = ThrowerOf(Owner->Class->GetName(), Owner->K2_GetActorLocation());
    FSyncedTimer Entry;
    Entry.Timer = FKept(Timer);
    Entry.Owner = FKept(Owner);
    Entry.At = GetTickCount64();
    Entry.Duration = Timer->TimerDuration;
    SyncedTimers.push_back(Entry);
}

// L'horloge native de ces minuteurs vaut toujours 0 : l'heure de fin n'arrive jamais. On
// envoie donc la duree (+1000, pour la reconnaitre) et la DLL du client compte elle-meme.
static const float kTimerMark = 1000.f;

static void Advance(FFlight& Flight, AActor* Projectile, float Until);

static void SendPath(const FFlight& Flight, AActor* Projectile, UPrecalculatedProjectileMovementComponent* Movement, float Duration)
{
    UFunction* Function = Movement->Class->FindFunction("MulticastSetPath");
    std::vector<FCalculatedProjectileStep> Steps;
    FFlight Copy = Flight;
    for (float Time = 0.f; Time < Duration + 0.02f; Time += 0.035f)
    {
        Advance(Copy, Projectile, min(Time, Duration));
        FCalculatedProjectileStep Step{};
        Step.Timestamp = min(Time, Duration);
        Step.Location = Copy.At;
        Steps.push_back(Step);
    }
    struct { void* Data; int Num, Max; } Parms{ Steps.data(), (int)Steps.size(), (int)Steps.size() };
    if (Function)
        Movement->ProcessEvent(Function, &Parms);
    AresLog("[Sorts] trajectoire envoyee: %d etapes, de (%.0f %.0f %.0f) a (%.0f %.0f %.0f)", (int)Steps.size(), Flight.At.X, Flight.At.Y, Flight.At.Z, Copy.At.X, Copy.At.Y, Copy.At.Z);
}
static void PrepareFlight(FSyncedTimer& Entry, AActor* Projectile, UPrecalculatedProjectileMovementComponent* Movement)
{

    FFlight& Flight = Entry.Flight;
    Entry.bFlies = true;
    Flight.At = Projectile->K2_GetActorLocation();
    const FVector Velocity = Movement->Velocity;
    const float Speed = sqrtf(Velocity.X * Velocity.X + Velocity.Y * Velocity.Y + Velocity.Z * Velocity.Z);
    Flight.Direction = Speed > 50.f ? FVector(Velocity.X / Speed, Velocity.Y / Speed, Velocity.Z / Speed) : Projectile->GetActorForwardVector();
    if (Speed > 50.f)
        Flight.Speed = Speed;
    else if (const float* Default = ValueOf<float>(Movement, "ProjectileSpeed"))
        Flight.Speed = *Default;
    const float Flat = max(0.01f, sqrtf(Flight.Direction.X * Flight.Direction.X + Flight.Direction.Y * Flight.Direction.Y));
    const FVector Right(-Flight.Direction.Y / Flat, Flight.Direction.X / Flat, 0.f);
    Flight.Up = UKismetMathLibrary::Cross_VectorVector(Flight.Direction, Right);
    Flight.Side = Projectile->Class->GetName().find("Right") != std::string::npos ? 1.f : -1.f;
    UObject* Module = ReadObject(Projectile, "ForceModule");
    UObject* Defaults = Module && Module->IsA(UClass::StaticClass()) ? ((UClass*)Module)->DefaultObject : Module;
    if (UObject* Curve = Defaults && FindProperty(Defaults, "HorizontalSpeedCurve") ? ReadObject(Defaults, "HorizontalSpeedCurve") : nullptr)
        Flight.SpeedCurve = Curve->Cast<UCurveFloat>();
    if (UObject* Curve = Defaults && FindProperty(Defaults, "AngleCurve") ? ReadObject(Defaults, "AngleCurve") : nullptr)
        Flight.AngleCurve = Curve->Cast<UCurveFloat>();
    Projectile->SetReplicateMovement(false); // le client suit la trajectoire envoyee
    AresLog("[Sorts] trajectoire calculee par le GS: vitesse=%.0f courbes=%s/%s cote=%.0f", Flight.Speed, NameOf(Flight.SpeedCurve).c_str(), NameOf(Flight.AngleCurve).c_str(), Flight.Side);
    SendPath(Flight, Projectile, Movement, Entry.Duration);
}

static void Advance(FFlight& Flight, AActor* Projectile, float Until)
{
    while (Flight.Time < Until && !Flight.bBlocked)
    {
        const float Step = min(0.01f, max(0.001f, Until - Flight.Time));
        Flight.Time += Step;
        const float Speed = Flight.Speed * (Flight.SpeedCurve ? Flight.SpeedCurve->GetFloatValue(Flight.Time) : 1.f);
        const float Angle = Flight.AngleCurve ? Flight.AngleCurve->GetFloatValue(Flight.Time) * Flight.Side : 0.f;
        const FVector Way = UKismetMathLibrary::RotateAngleAxis(Flight.Direction, Angle, Flight.Up);
        const FVector Next(Flight.At.X + Way.X * Speed * Step, Flight.At.Y + Way.Y * Speed * Step, Flight.At.Z + Way.Z * Speed * Step);
        const FVector Ahead(Next.X + Way.X * 12.f, Next.Y + Way.Y * 12.f, Next.Z + Way.Z * 12.f);
        if (!IsClear(Flight.At, Ahead, Projectile, Projectile->Instigator))
            Flight.bBlocked = true;
        else
            Flight.At = Next;
    }
}

static void Fly(FFlight& Flight, AActor* Projectile, float Until)
{
    Advance(Flight, Projectile, Until);
    Projectile->K2_SetActorLocationAndRotation(Flight.At, Projectile->K2_GetActorRotation(), false, nullptr, true);
}

// --- Aveuglement -------------------------------------------------------------------------------
struct FBlindEffect { FKept Pawn; FEffectID ID; uint64 Until; };
static std::vector<FBlindEffect> BlindEffects;
static uint64 LastBlindAt = 0;

static void BlindCharacter(AShooterCharacter* Character, float Seconds, UObject* Source, bool bNative)
{
    LastBlindAt = GetTickCount64();
    const uint64 Until = LastBlindAt + (uint64)(Seconds * 1000.f);
    for (FBot& Bot : Bots)
        if (Bot.Pawn == Character)
        {
            Bot.BlindUntil = max(Bot.BlindUntil, Until);
            Bot.Target = nullptr;
            AresLog("[Flash] bot %d aveugle %.1f s", Bot.Index, Seconds);
            return;
        }
    AresLog("[Flash] joueur aveugle %.1f s (effet %s)", Seconds, bNative ? "du jeu" : "envoye par le GS");
    if (bNative)
        return;
    static UClass* Effect = nullptr;
    if (!Effect)
        for (UClass* Class : GetObjectsOfClass<UClass>())
            if (Class->GetName() == "FXC_Phoenix_E_Blinded_Production_C")
                Effect = Class;
    if (!Effect)
    {
        AresLog("[Flash] effet d'aveuglement pas charge");
        return;
    }
    const std::string Path = Effect->Outer->Name.GetRawString();
    FBlindEffect Entry{ FKept(Character), {}, Until };
    if (SendPawnEffect(Character, std::wstring(Path.begin(), Path.end()), Source, &Entry.ID))
        BlindEffects.push_back(Entry);
}

static std::unordered_map<UObject*, uint64> StimmedAt; // balise de Brimstone, voir Sarge.inl
static UFunction::FNativeFuncPtr CreateAndApplyBuffOG;
static void CreateAndApplyBuffFixed(void* Context, void* Stack, void* Result)
{
    uint8* Start = CodeOf(Stack);
    CreateAndApplyBuffOG(Context, Stack, Result);
    if (!Start || !Context)
        return;
    uint8* End = CodeOf(Stack);
    FBuffParams In{};
    CodeOf(Stack) = Start;
    const bool bRead = ReadBuffParams(Stack, &In);
    CodeOf(Stack) = End;
    if (!bRead || !In.Class)
        return;
    const std::string Name = In.Class->GetName();
    const int Handle = Result ? *(int*)Result : -1;
    AShooterCharacter* Character = ((UObject*)Context)->Cast<AShooterCharacter>();
    if (Handle >= 0 && Name.find("Buff_Sarge_E_Stim_C") == 0)
        StimmedAt[(UObject*)Context] = GetTickCount64();
    static int Lines = 0;
    if (Lines++ < 80)
        AresLog("[Buff] %s sur %s, niveau=%.2f, poignee=%d", Name.c_str(), NameOf((UObject*)Context).c_str(), In.Level, Handle);
    if (Character && In.Level > 0.f && Name.find("Minimap") == std::string::npos && (Name.find("Flash") != std::string::npos || Name.find("Blind") != std::string::npos))
        BlindCharacter(Character, min(6.f, In.Level), In.Causer, Handle >= 0);
}

// Secours si le blueprint n'a aveugle personne : qui voit l'explosion, et la regarde ?
static void FlashFrom(const FVector& At, AActor* Projectile, float Seconds)
{
    auto Looks = [&](const FVector& Eye, float Yaw) {
        const float X = At.X - Eye.X, Y = At.Y - Eye.Y, Length = max(1.f, sqrtf(X * X + Y * Y));
        return (X * cosf(Yaw * 0.01745329f) + Y * sinf(Yaw * 0.01745329f)) / Length > 0.1f;
    };
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        const FVector Center = Bot.Pawn->K2_GetActorLocation(), Eye(Center.X, Center.Y, Center.Z + 64.f);
        if (Looks(Eye, Bot.Yaw) && IsClear(Eye, At, Bot.Pawn, Projectile))
            BlindCharacter(Bot.Pawn, Seconds, nullptr, false);
    }
    for (AShooterPlayerController* PC : GetPlayers())
    {
        const FVector Center = PC->CachedShooterCharacter->K2_GetActorLocation(), Eye(Center.X, Center.Y, Center.Z + 64.f);
        if (!IsPlayerDead(PC) && Looks(Eye, PC->GetControlRotation().Yaw) && IsClear(Eye, At, PC->CachedShooterCharacter, Projectile))
        {
            static UClass* Buff = nullptr;
            if (!Buff)
                for (UClass* Class : GetObjectsOfClass<UClass>())
                    if (Class->GetName() == "Buff_Phoenix_E_Flash_Production_C")
                        Buff = Class;
            const int Handle = Buff ? PC->CachedShooterCharacter->CreateAndApplyBuff(Buff, Projectile, PC->CachedShooterCharacter, Seconds, false).Handle : -1;
            BlindCharacter(PC->CachedShooterCharacter, Seconds, Projectile, Handle >= 0);
        }
    }
}

struct FFlashCheck { FKept Projectile; FVector At; uint64 Time, From; bool bBreach; };
static std::vector<FFlashCheck> FlashChecks;

static void TickSyncedTimers()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < SyncedTimers.size();)
    {
        FSyncedTimer& Entry = SyncedTimers[i];
        USyncedTimerComponent* Timer = (USyncedTimerComponent*)Entry.Timer.Get();
        AActor* Owner = Entry.Owner.Actor();
        if (!Timer || !Owner)
        {
            SyncedTimers.erase(SyncedTimers.begin() + i);
            continue;
        }
        if (!Entry.bStarted)
        {
            if (Now - Entry.At < 60) // le client doit d'abord connaitre le projectile
            {
                ++i;
                continue;
            }
            Entry.bStarted = true;
            Entry.At = Now;
            UActorComponent* Component = Owner->GetComponentByClass(UPrecalculatedProjectileMovementComponent::StaticClass());
            bool bHandled = false; // un seul minuteur conduit le projectile : le plus long
            for (const FSyncedTimer& Other : SyncedTimers)
                bHandled |= &Other != &Entry && Other.Owner.Object == Owner && Other.Duration > Entry.Duration;
            if (Component && !bHandled)
                PrepareFlight(Entry, Owner, (UPrecalculatedProjectileMovementComponent*)Component);
            Timer->MulticastSetNetExpireTime(kTimerMark + Entry.Duration);
            AresLog("[Sorts] minuteur %s de %s: %.2f s", Timer->GetName().c_str(), Owner->GetName().c_str(), Entry.Duration);
        }
        const float Elapsed = (Now - Entry.At) / 1000.f;
        if (Entry.bFlies)
            Fly(Entry.Flight, Owner, min(Elapsed, Entry.Duration));
        if (Elapsed < Entry.Duration)
        {
            ++i;
            continue;
        }

        const FSyncedTimer Done = Entry;
        SyncedTimers.erase(SyncedTimers.begin() + i);
        const std::string Name = Owner->Class->GetName();
        const FVector At = Owner->K2_GetActorLocation();
        bool bLast = true;
        for (const FSyncedTimer& Other : SyncedTimers)
            bLast &= Other.Owner.Object != Done.Owner.Object;
        AresLog("[Sorts] minuteur fini: %s de %s", Timer->GetName().c_str(), Name.c_str());
        if (bLast && (Name.find("_E_Flare") != std::string::npos || Name.find("Flash") != std::string::npos))
            FlashChecks.push_back({ Done.Owner, At, Now + 50, Now, Name.find("_Breach_") != std::string::npos });
        Broadcast(&Timer->OnTimerExpired, nullptr);
        break; // la liste a pu changer pendant l'appel
    }

    if (!FlashChecks.empty() && Now >= FlashChecks.front().Time)
    {
        const FFlashCheck Check = FlashChecks.front();
        FlashChecks.erase(FlashChecks.begin());
        if (LastBlindAt < Check.From)
            FlashFrom(Check.At, Check.Projectile.Actor(), Check.bBreach ? 1.5f : 1.1f);
    }
    for (size_t i = 0; i < BlindEffects.size(); i++)
        if (Now >= BlindEffects[i].Until)
        {
            const FBlindEffect Done = BlindEffects[i];
            BlindEffects.erase(BlindEffects.begin() + i);
            AActor* Pawn = Done.Pawn.Actor();
            UActorComponent* Component = Pawn ? Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass()) : nullptr;
            if (UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr)
                SendStop(Manager, &Done.ID);
            break;
        }
}

// --- Feu au sol ------------------------------------------------------------------------------
struct FFireZone { FVector At; FKept Owner; uint64 From, Until; float Radius; bool bHeals; bool bAcid = false; };
static std::vector<FFireZone> Fires;

struct FClientFire
{
    struct FCell { FVector At; uint64 Time; bool bDecal; };
    std::vector<FCell> Cells;
    std::vector<FKept> Emitters;
    FKept Fire, Decal;
    FVector Center;
    float Radius = 450.f;
    uint64 Until = 0;
    bool bFading = false;
};
static std::vector<FClientFire> ClientFireList;

static void StartClientFire(ACellularPatch* Patch, float Duration, float Radius)
{
    FClientFire Fire;
    APlayerController* PC = UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0);
    const bool bMine = !Patch->Instigator || (PC && PC->Pawn == Patch->Instigator);
    UObject* Template = ReadObject(Patch, bMine ? "FriendlyPatchEffectTemplate" : "EnemyPatchEffectTemplate");
    UObject* Decal = ReadObject(Patch, bMine ? "FriendlyDecalEffectTemplate" : "EnemyDecalEffectTemplate");
    Fire.Fire = FKept(Template);
    Fire.Decal = FKept(Decal);
    Fire.Radius = Radius;
    const uint64 Now = GetTickCount64();
    Fire.Until = Now + (uint64)(Duration * 1000.f);

    FVector Center = Patch->K2_GetActorLocation(), Floor = Center;
    if (FindFloor(FVector(Center.X, Center.Y, Center.Z - 50.f), Patch, Patch->Instigator, Floor))
        Center = Floor;
    Fire.Center = Center;
    const int Density = max(1, min(3, ValueOf<int32>(Patch, "PatchVFXDensityMultiple") ? *ValueOf<int32>(Patch, "PatchVFXDensityMultiple") : 1));
    const float Cell = Patch->CellSize > 20.f ? Patch->CellSize : 200.f, Step = Cell / Density;
    const float Yaw = Patch->K2_GetActorRotation().Yaw * 0.01745329f;
    for (int A = -5; A <= 5; A++)
        for (int B = -5; B <= 5; B++)
        {
            const float X = A * Cell, Y = B * Cell, Length = sqrtf(X * X + Y * Y);
            if (Length > Radius - Cell / 2.f + 1.f)
                continue;
            for (int C = 0; C < Density * Density; C++)
            {
                const float U = X + (C % Density + 0.5f) * Step - Cell / 2.f, V = Y + (C / Density + 0.5f) * Step - Cell / 2.f;
                FVector At(Center.X + U * cosf(Yaw) - V * sinf(Yaw), Center.Y + U * sinf(Yaw) + V * cosf(Yaw), Center.Z);
                if (!FindFloor(FVector(At.X, At.Y, Center.Z), Patch, Patch->Instigator, Floor) || fabsf(Floor.Z - Center.Z) > 130.f)
                    continue;
                if (!IsClear(FVector(Center.X, Center.Y, Center.Z + 60.f), FVector(At.X, At.Y, max(Center.Z, Floor.Z) + 50.f), Patch, Patch->Instigator))
                    continue; // derriere un mur
                At.Z = Floor.Z;
                Fire.Cells.push_back({ At, Now + (uint64)(sqrtf(U * U + V * V) / 600.f * 1000.f), C == 0 });
            }
        }
    AresLog("[Feu] %s: %d flammes, effet=%s, sol=%s, duree=%.1f", Patch->GetName().c_str(), (int)Fire.Cells.size(), NameOf(Template).c_str(), NameOf(Decal).c_str(), Duration);
    ClientFireList.push_back(Fire);
}

static void ClientFiresUnsafe()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < ClientFireList.size(); i++)
    {
        FClientFire& Fire = ClientFireList[i];
        if (Now >= Fire.Until)
        {
            const bool bEnd = Now >= Fire.Until + 2500;
            if (!Fire.bFading || bEnd)
                for (const FKept& Kept : Fire.Emitters)
                    if (UParticleSystemComponent* Emitter = (UParticleSystemComponent*)Kept.Get())
                    {
                        if (bEnd)
                            Emitter->K2_DestroyComponent(Emitter);
                        else
                            Emitter->Deactivate();
                    }
            Fire.bFading = true;
            if (bEnd)
            {
                ClientFireList.erase(ClientFireList.begin() + i);
                return;
            }
            continue;
        }
        for (size_t c = 0; c < Fire.Cells.size();)
        {
            const FClientFire::FCell Cell = Fire.Cells[c];
            if (Now < Cell.Time)
            {
                ++c;
                continue;
            }
            Fire.Cells.erase(Fire.Cells.begin() + c);
            auto Spawn = [&](const FKept& Kept) -> UParticleSystemComponent* {
                UObject* Template = Kept.Get();
                UParticleSystem* System = Template ? Template->Cast<UParticleSystem>() : nullptr;
                UParticleSystemComponent* Emitter = System ? UGameplayStatics::SpawnEmitterAtLocation(UWorld::GetWorld(), System, Cell.At, FRotator(0.f, 0.f, 0.f), FVector(1.f, 1.f, 1.f), false, EPSCPoolMethod::None, false, 0.f) : nullptr;
                if (Emitter)
                    Fire.Emitters.push_back(FKept(Emitter));
                return Emitter;
            };
            Spawn(Fire.Fire);
            if (UParticleSystemComponent* Ground = Cell.bDecal ? Spawn(Fire.Decal) : nullptr)
            {
                Ground->SetVectorParameter(FName(L"PatchCenter"), Fire.Center);
                Ground->SetFloatParameter(FName(L"PatchRadiusAndHeight"), Fire.Radius * 1.11f);
            }
        }
    }
}

// --- Client : minuteurs et trajectoires des projectiles, ecran blanc --------------------------
struct FClientTimer { FKept Timer; uint64 End; };
struct FClientPath { FKept Owner; std::vector<FCalculatedProjectileStep> Steps; uint64 Start; };
static std::vector<FClientTimer> ClientTimers;
static std::vector<FClientPath> ClientPaths;

bool OnClientTimer(UObject* Object, const void* Params) // Launch.cpp ; vrai si traite ici
{
    const float Value = *(const float*)Params;
    if (!Object || Value < kTimerMark)
        return false;
    USyncedTimerComponent* Timer = (USyncedTimerComponent*)Object;
    float Left = Value - kTimerMark;
    ClientTimers.push_back({ FKept(Timer), GetTickCount64() + (uint64)(Left * 1000.f) });
    AresLog("[Sorts] minuteur recu: %s de %s, %.2f s", Timer->GetName().c_str(), NameOf(Timer->GetOwner()).c_str(), Left);
    Broadcast(&Timer->OnTimerStarted, &Left);
    return true;
}

bool OnClientPath(UObject* Object, const void* Params) // Launch.cpp
{
    AActor* Owner = Object ? ((UActorComponent*)Object)->GetOwner() : nullptr;
    const FCalculatedProjectileStep* Data = *(const FCalculatedProjectileStep* const*)Params;
    const int Count = *(const int*)(__int64(Params) + 8);
    if (!Owner || !Data || Count < 2 || Count > 500)
        return false;
    ClientPaths.push_back({ FKept(Owner), std::vector<FCalculatedProjectileStep>(Data, Data + Count), GetTickCount64() });
    AresLog("[Sorts] trajectoire recue: %s, %d etapes", Owner->GetName().c_str(), Count);
    return true;
}

static void ClientTimersUnsafe()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < ClientPaths.size();)
    {
        FClientPath& Path = ClientPaths[i];
        AActor* Owner = Path.Owner.Actor();
        const float Time = (Now - Path.Start) / 1000.f;
        if (!Owner || Time > Path.Steps.back().Timestamp + 1.f)
        {
            ClientPaths.erase(ClientPaths.begin() + i);
            continue;
        }
        size_t Next = 1;
        while (Next + 1 < Path.Steps.size() && Path.Steps[Next].Timestamp < Time)
            ++Next;
        const FCalculatedProjectileStep &A = Path.Steps[Next - 1], &B = Path.Steps[Next];
        const float Part = max(0.f, min(1.f, (Time - A.Timestamp) / max(0.001f, B.Timestamp - A.Timestamp)));
        const FVector At(A.Location.X + (B.Location.X - A.Location.X) * Part, A.Location.Y + (B.Location.Y - A.Location.Y) * Part, A.Location.Z + (B.Location.Z - A.Location.Z) * Part);
        Owner->K2_SetActorLocationAndRotation(At, Owner->K2_GetActorRotation(), false, nullptr, true);
        ++i;
    }
    for (size_t i = 0; i < ClientTimers.size(); i++)
        if (Now >= ClientTimers[i].End)
        {
            USyncedTimerComponent* Timer = (USyncedTimerComponent*)ClientTimers[i].Timer.Get();
            ClientTimers.erase(ClientTimers.begin() + i);
            if (Timer && Timer->GetOwner() && !Timer->GetOwner()->bActorIsBeingDestroyed)
            {
                AresLog("[Sorts] minuteur fini (client): %s", Timer->GetName().c_str());
                Broadcast(&Timer->OnTimerExpired, nullptr);
            }
            break; // la liste a pu changer pendant l'appel
        }
}

static UObject* BlindSource = nullptr;
static uint64 BlindFrom = 0, BlindEnd = 0; // BlindEnd : debut du retour de la vue

void OnBlindEffect(UObject* Effect, const void* Params, bool bStart) // Launch.cpp
{
    if (bStart)
    {
        APlayerController* PC = UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0);
        if (!PC || !PC->Pawn || *(UObject* const*)Params != PC->Pawn)
            return;
        BlindSource = Effect;
        BlindFrom = GetTickCount64();
        BlindEnd = BlindFrom + 1500; // au plus, si l'arret se perd
        AresLog("[Flash] ecran blanc: %s", Effect->GetName().c_str());
    }
    else if (Effect == BlindSource && BlindSource)
    {
        BlindSource = nullptr;
        BlindEnd = min(BlindEnd, GetTickCount64());
    }
}

void DrawBlind(UObject* Object) // Launch.cpp, pendant le dessin du HUD
{
    const uint64 Now = GetTickCount64();
    if (!BlindFrom || Now >= BlindEnd + 500)
        return;
    AHUD* Hud = Object ? Object->Cast<AHUD>() : nullptr;
    if (!Hud || !Hud->Canvas)
        return;
    FLinearColor Color{};
    Color.R = 1.f;
    Color.G = 0.97f;
    Color.B = 0.9f;
    Color.A = Now < BlindEnd ? 0.97f : 0.97f * (1.f - (Now - BlindEnd) / 500.f);
    Hud->DrawRect(Color, 0.f, 0.f, (float)Hud->Canvas->SizeX, (float)Hud->Canvas->SizeY);
}

static void ClientProjectiles()
{
    static int Errors = 0;
    if ((ClientTimers.empty() && ClientPaths.empty()) || Errors >= 5)
        return;
    if (!RunGuarded(ClientTimersUnsafe))
    {
        ++Errors;
        ClientTimers.clear();
        ClientPaths.clear();
        AresLog("[Sorts] ERREUR %d/5 dans les projectiles du client", Errors);
    }
}

static void ClientFires()
{
    static bool bBroken = false;
    if (!ClientFireList.empty() && !bBroken && !RunGuarded(ClientFiresUnsafe))
    {
        bBroken = true;
        AresLog("[Feu] ERREUR : flammes coupees");
    }
}

void OnPatchBegin(UObject* Object, bool bClient) // Launch.cpp, apres ReceiveBeginPlay
{
    ACellularPatch* Patch = Object && Object->IsA(ACellularPatch::StaticClass()) ? (ACellularPatch*)Object : nullptr;
    const float* Duration = Patch ? ValueOf<float>(Patch, "FireActiveDuration") : nullptr;
    if (!Duration)
        return;
    const float* Radius = ValueOf<float>(Patch, "ClampedRadius");
    const float Reach = Radius && *Radius > 100.f ? *Radius : 450.f;
    if (bClient)
    {
        StartClientFire(Patch, *Duration, Reach);
        return;
    }
    const uint64 Now = GetTickCount64();
    if (!Patch->Instigator)
        Patch->Instigator = ThrowerOf(Patch->Class->GetName(), Patch->K2_GetActorLocation());
    Fires.push_back({ Patch->K2_GetActorLocation(), FKept(Patch->Instigator), Now + 200, Now + (uint64)(*Duration * 1000.f), Reach, Patch->GetName().find("Phoenix") != std::string::npos, Patch->GetName().find("Pandemic") != std::string::npos });
    AresLog("[Feu] %s: %.1f s, rayon %.0f, lanceur=%s", Patch->GetName().c_str(), *Duration, Reach, NameOf(Patch->Instigator).c_str());
}

// --- Degats et soins des zones ------------------------------------------------------------------
static AAresEquippable* FindAbility(AShooterCharacter* Character, const char* Part)
{
    if (Character->Inventory)
        for (UItemSlot* Slot : Character->Inventory->ItemSlots)
            if (AAresEquippable* Item = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr)
                if (Item->GetName().find(Part) != std::string::npos)
                    return Item;
    return nullptr;
}

static void BurnZone(UObject* Owner, bool bHeals, float Damage, float Heal, const char* Ability, const std::function<bool(const FVector&)>& Inside)
{
    AShooterPlayerController* Killer = nullptr;
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC->CachedShooterCharacter == Owner)
            Killer = PC;
    AAresEquippable* Item = Killer ? FindAbility(Killer->CachedShooterCharacter, Ability) : nullptr;
    for (FBot& Bot : Bots)
        if (Bot.Pawn && !Bot.bDead && Inside(Bot.Pawn->K2_GetActorLocation()))
        {
            HitBot(Bot, Killer, Item, Damage, false, Bot.Pawn->K2_GetActorLocation(), FVector(0.f, 0.f, 1.f));
            if (!Bot.bDead)
                Bot.NextGoal = 0; // il cherche a sortir
        }
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        if (IsPlayerDead(PC) || !Inside(Character->K2_GetActorLocation()))
            continue;
        if (Character == Owner && bHeals)
        {
            UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
            if (Health && Health->Life < Health->MaximumLife)
            {
                SetLife(Health, min(Health->MaximumLife, Health->Life + Heal));
                Character->ForceNetUpdate();
            }
        }
        else if (Hurt(Character, Damage, true))
            KillPlayer(PC, "le feu");
    }
}

static void TickZones()
{
    static uint64 Next = 0;
    const uint64 Now = GetTickCount64();
    if (Now < Next || (Fires.empty() && Walls.empty()))
        return;
    Next = Now + 250;
    const bool bActive = GetGameState()->Phase == EAresGamePhase::InRound;
    for (size_t i = 0; i < Fires.size();)
    {
        if (Now >= Fires[i].Until)
        {
            Fires.erase(Fires.begin() + i);
            continue;
        }
        const FFireZone Fire = Fires[i++];
        if (Fire.bAcid && bActive && Now >= Fire.From) // acide : dedans, les balles font le double
            for (FBot& Bot : Bots)
                if (Bot.Pawn && !Bot.bDead && Distance2D(Bot.Pawn->K2_GetActorLocation(), Fire.At) < Fire.Radius && fabsf(Bot.Pawn->K2_GetActorLocation().Z - Fire.At.Z - 85.f) < 175.f)
                    Bot.FragileUntil = Now + 400;
        if (bActive && Now >= Fire.From)
            BurnZone(Fire.Owner.Get(), Fire.bHeals, Fire.bAcid ? 6.25f : 15.f, 3.f, Fire.bAcid ? "Pandemic_Q" : Fire.bHeals ? "Phoenix_4" : "Sarge_Q", [&](const FVector& At) { return Distance2D(At, Fire.At) < Fire.Radius && At.Z > Fire.At.Z - 90.f && At.Z < Fire.At.Z + 260.f; });
    }
    for (size_t i = 0; i < Walls.size();)
    {
        AActor* Actor = Walls[i].Actor.Actor();
        if (!Actor)
        {
            Walls.erase(Walls.begin() + i);
            continue;
        }
        const size_t Before = Walls[i].Points.size();
        ReadWallPoints(Walls[i], Actor);
        if (!Before && !Walls[i].Points.empty())
            AresLog("[Mur] %s: premiers points poses (%d)", Actor->GetName().c_str(), (int)Walls[i].Points.size());
        const FWallZone Wall = Walls[i++];
        if (bActive && Wall.bHeals && WallIsUp(Wall)) // mur de feu ; les autres murs ne brulent pas
            BurnZone(Wall.Owner.Get(), true, 8.f, 2.f, "Phoenix_Q", [&](const FVector& At) { return WallDistance(Wall, At) < 70.f; });
    }
}

// --- Ultime de Phoenix : mourir pendant l'ultime ramene au point de depart ------------------------
static std::unordered_map<AShooterCharacter*, uint64> UntouchableUntil;

// L'etat de teleportation du jeu ne fait plus rien : on ramene le joueur nous-memes.
struct FReturnPoint { FVector At; FRotator Rotation; uint64 GoAt = 0; };
static std::unordered_map<AShooterPlayerController*, FReturnPoint> ReturnPoints;

static UObject* PreventingDeath(AShooterCharacter* Character) // l'etat, s'il est en cours
{
    UItemSlot* Slot = Character->Inventory ? Character->Inventory->ItemSlots[(uint8)EAresItemSlot::Ultimate] : nullptr;
    UObject* Item = Slot ? Slot->Contents : nullptr;
    if (!Item || Item->GetName().find("Phoenix_X") == std::string::npos)
        return nullptr;
    if (!FindProperty(Item, "SelfResStateMachine") || !FindProperty(Item, "PreventDeathState"))
        return nullptr;
    UObject* Found = ReadObject(Item, "SelfResStateMachine");
    UObject* State = ReadObject(Item, "PreventDeathState");
    UStateMachineComponent* Machine = Found ? Found->Cast<UStateMachineComponent>() : nullptr;
    return Machine && State && Machine->GetCurrentState() == State ? State : nullptr;
}

static bool SavedByUltimate(AShooterCharacter* Character) // Hurt, coup mortel
{
    UObject* State = PreventingDeath(Character);
    if (!State)
        return false;
    UntouchableUntil[Character] = GetTickCount64() + 2000;
    AresLog("[Ultime] mort evitee, retour au point de depart");
    CallSimple(State, "Multicast Death Prevented");
    return true;
}

static bool IsDismissed(AShooterCharacter* Character); // Reyna.inl
static bool IsUntouchable(AShooterCharacter* Character)
{
    if (IsDismissed(Character))
        return true;
    auto It = UntouchableUntil.find(Character);
    return It != UntouchableUntil.end() && GetTickCount64() < It->second;
}

static void TickSelfRes()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 50;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        auto It = ReturnPoints.find(PC);
        if (It == ReturnPoints.end() || !It->second.GoAt || GetTickCount64() < It->second.GoAt)
            continue;
        const FReturnPoint Point = It->second;
        ReturnPoints.erase(It);
        if (IsPlayerDead(PC) || GetGameState()->Phase != EAresGamePhase::InRound)
            continue;
        AresLog("[Ultime] retour en (%.0f %.0f %.0f)", Point.At.X, Point.At.Y, Point.At.Z);
        StartTeleport(PC, Point.At, Point.Rotation);
    }
    static std::unordered_map<AShooterPlayerController*, bool> Active;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        const bool bNow = PreventingDeath(PC->CachedShooterCharacter) != nullptr;
        bool& bBefore = Active[PC];
        if (bNow != bBefore)
            AresLog("[Ultime] Phoenix: %s", bNow ? "protege" : "fin, vie rendue");
        if (bNow && !bBefore)
            ReturnPoints[PC] = { PC->CachedShooterCharacter->K2_GetActorLocation(), FRotator(0.f, PC->GetControlRotation().Yaw, 0.f), 0 };
        if (bBefore && !bNow && !IsPlayerDead(PC))
        {
            auto It = ReturnPoints.find(PC);
            if (It != ReturnPoints.end())
                It->second.GoAt = GetTickCount64() + 1000; // duree de l'etat de disparition
            UntouchableUntil[PC->CachedShooterCharacter] = GetTickCount64() + 2400;
            if (UDamageSectionComponent* Health = GetSection(PC->CachedShooterCharacter, EDamageSectionType::Health))
                SetLife(Health, Health->MaximumLife);
        }
        bBefore = bNow;
    }
}

#include "Omen.inl"
#include "Sova.inl"
#include "Cypher.inl"
#include "Reyna.inl"
#include "Thorne.inl"
#include "Clay.inl"
#include "Viper.inl"
#include "Killjoy.inl"
#include "Sarge.inl"
#include "Breach.inl"
#include "Report.inl"
#include "Thrown.inl"

static void OnZoneCreated(AActor* Zone)
{
    if (Zone->Class->GetName().find("Zone_Wraith_4") == 0)
        OmenSmokeAt = GetTickCount64();
}

// --- Installation et boucle ------------------------------------------------------------------------
static bool ReplaceNative(UClass* Class, const char* Name, UFunction::FNativeFuncPtr Fixed, UFunction::FNativeFuncPtr& OG)
{
    UFunction* Function = Class ? Class->FindFunction(Name) : nullptr;
    if (!Function || !Function->ExecFunction)
        return false;
    OG = Function->ExecFunction;
    Function->ExecFunction = Fixed;
    return true;
}

static void TickAbilitiesUnsafe()
{
    static bool bInstalled = false;
    if (!bInstalled)
    {
        bInstalled = true;
        const bool A = ReplaceNative(UShooterBlueprintLibrary::StaticClass(), "SpawnGameObject", SpawnGameObjectFixed, SpawnGameObjectOG);
        const bool B = ReplaceNative(USyncedTimerComponent::StaticClass(), "AuthStartTimer", AuthStartTimerFixed, AuthStartTimerOG);
        const bool C = ReplaceNative(AShooterCharacter::StaticClass(), "CreateAndApplyBuff", CreateAndApplyBuffFixed, CreateAndApplyBuffOG);
        AresLog("[Sorts] fonctions completees: objets=%d minuteurs=%d buffs=%d", (int)A, (int)B, (int)C);
    }
    TickSyncedTimers();
    TickZones();
    TickSelfRes();
    TickOmen();
    TickSova();
    TickCypher();
    TickReyna();
    TickSage();
    TickRaze();
    TickViper();
    TickKilljoy();
    TickSarge();
    TickBreach();
}

static void TickAbilities()
{
    static int Errors = 0;
    if (Errors < 5 && !RunGuarded(TickAbilitiesUnsafe))
    {
        ++Errors;
        SyncedTimers.clear();
        FlashChecks.clear();
        Fires.clear();
        Walls.clear();
        ResetOmen();
        ResetSova();
        ResetCypher(false);
        ResetReyna(false);
        ResetSage(false);
        ResetRaze(false);
        ResetViper(false);
        ResetKilljoy(false);
        ResetSarge(false);
        ResetBreach(false);
        AresLog("[Sorts] ERREUR %d/5 dans les sorts", Errors);
    }
}

static void ResetAbilities() // debut de manche
{
    Fires.clear();
    Walls.clear();
    FlashChecks.clear();
    UntouchableUntil.clear();
    ReturnPoints.clear();
    ResetOmen();
    ResetSova();
    ResetCypher(true);
    ResetReyna(true);
    ResetSage(true);
    ResetRaze(true);
    ResetViper(true);
    ResetKilljoy(true);
    ResetSarge(true);
    ResetBreach(true);
}

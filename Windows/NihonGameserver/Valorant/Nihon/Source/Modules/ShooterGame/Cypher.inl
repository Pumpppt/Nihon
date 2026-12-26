// Cypher (Gumshoe), inclus par Abilities.inl, apres Sova.inl.
//
// Le jeu pose lui-meme cages, fils et camera. Le GS ajoute ce qui n'est plus dans l'exe : la
// touche "utiliser" (declencher une cage, reprendre un objet), les bots pris dans un fil, et
// complete la camera et l'ultime quand le jeu ne va pas au bout.

static const int kActivationKeys = 0x20F; // CurrentActivationInputStates, indexe par EAresItemSlot
static const int kCameraKey = kActivationKeys + 5;
static const int kUltimateKey = kActivationKeys + 9;

static std::vector<FSovaEvent> CypherEvents;

struct FCypherObject
{
    FKept Actor;
    char Kind = 0; // C cage au sol, Z cage ouverte, W fil, D flechette, Q camera
    FVector Last;
    uint64 Born = 0, MovedAt = 0;
    uint64 UsedAt = 0;    // touche utiliser
    bool bPickup = false; // repris, et non declenche
    int Charges = 0;      // avant la reprise
    int Step = 0;
    uint64 CaughtAt = 0;  // fil : bot attrape
    int Bot = -1;
    float Life = 0.f;
};
static std::vector<FCypherObject> CypherObjects;

struct FCypher
{
    uint64 ScanUntil = 0;
    uint64 WireAt = 0;             // fils a controler
    FVector Eye, Way;              // visee au moment de la pose
    uint64 PossessAt = 0, PilotAt = 0, LeaveAt = 0, LeftAt = 0;
    FKept Camera;
    bool bKeyUp = false;
    float BodyLife = 0.f;
    uint64 DartAt = 0;
    FVector DartEye, DartWay;
    uint64 UltAt = 0, UltKeyAt = 0, RevealAt = 0;
    bool bUltKey = false;
    uint64 UseSeen = 0;
    uint64 NoCameraAt = 0;
};
static std::unordered_map<AShooterPlayerController*, FCypher> Cyphers;

struct FCorpse { FKept Pawn; uint64 At; };
static std::vector<FCorpse> Corpses;

static void OnCypherState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!CypherEvents.empty() && CypherEvents.back().Item.Object == Ability && CypherEvents.back().State == Name && Now - CypherEvents.back().At < 60)
        return;
    if (CypherEvents.size() < 100)
        CypherEvents.push_back({ FKept(Ability), Name, Now });
}

static bool IsCypher(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Gumshoe") == 0; }
static bool IsCamera(UObject* Pawn) { return IsDrone(Pawn) && Pawn->Class->GetName().find("Pawn_Gumshoe") == 0; }

static FVector EyeOf(AShooterCharacter* Character)
{
    const FVector Body = Character->K2_GetActorLocation();
    return FVector(Body.X, Body.Y, Body.Z + (Character->BaseEyeHeight > 20.f ? Character->BaseEyeHeight : 64.f));
}

static float BodyLife(AShooterCharacter* Character)
{
    UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
    UDamageSectionComponent* Shield = GetSection(Character, EDamageSectionType::Shield);
    return (Health ? Health->Life : 0.f) + (Shield ? Shield->Life : 0.f);
}

static bool IsSet(UObject* Object, const char* Name)
{
    const uint8* Value = ValueOf<uint8>(Object, Name);
    return Value && *Value;
}

template <typename T>
static bool CallWith(UObject* Object, const char* Name, const T& Value) // fonction de blueprint, un parametre
{
    UFunction* Function = Object ? Object->Class->FindFunction(Name) : nullptr;
    if (!Function)
    {
        AresLog("[Cypher] %s: fonction %s introuvable", NameOf(Object).c_str(), Name);
        return false;
    }
    alignas(16) uint8 Parms[0x200] = {};
    static_assert(sizeof(T) <= sizeof(Parms), "CallWith");
    memcpy(Parms, &Value, sizeof(T));
    Object->ProcessEvent(Function, Parms);
    return true;
}

static UResourceComponent* ChargesOf(AAresEquippable* Item)
{
    static std::unordered_map<UObject*, UResourceComponent*> Known;
    if (!Item)
        return nullptr;
    auto It = Known.find(Item);
    if (It != Known.end() && It->second && It->second->Outer == Item)
        return It->second;
    UResourceComponent* Found = nullptr;
    for (UResourceComponent* Resource : GetObjectsOfClass<UResourceComponent>())
        if (Resource->Outer == Item && !Resource->IsA(UAmmoComponent::StaticClass()) && !Resource->IsA(UExternalResourceComponent::StaticClass()))
            Found = Resource;
    return Known[Item] = Found;
}

// --- Objets poses ---------------------------------------------------------------------------
static void AddCypherObject(AActor* Actor, char Kind)
{
    for (const FCypherObject& Known : CypherObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FCypherObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.Last = Actor->K2_GetActorLocation();
    Fresh.Born = Fresh.MovedAt = GetTickCount64();
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), Fresh.Last);
    Actor->bAlwaysRelevant = true; // sinon une camera lointaine n'existe pas chez le joueur
    AresLog("[Cypher] %c %s en (%.0f %.0f %.0f), lanceur=%s", Kind, Actor->GetName().c_str(), Fresh.Last.X, Fresh.Last.Y, Fresh.Last.Z, NameOf(Actor->Instigator).c_str());
    CypherObjects.push_back(Fresh);
}

static void FindCypherObjects()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 80;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            char Kind = 0;
            if (Class == "Projectile_Gumshoe_4_CageTrap_C")
                Kind = 'C';
            else if (Class == "Zone_Gumshoe_4_Cage_C")
                Kind = 'Z';
            else if (Class.find("GameObject_Gumshoe_E_TripWire") == 0)
                Kind = 'W';
            else if (Class == "GameObject_RemovableObject_GumshoeTrackingDart_C")
                Kind = 'D';
            else if (Class.find("Pawn_Gumshoe_Q") == 0)
                Kind = 'Q';
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddCypherObject(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
    for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        Look(Character);
}

static AShooterCharacter* FindCamera()
{
    for (const FCypherObject& Object : CypherObjects)
        if (Object.Kind == 'Q' && !Object.bPickup && Object.Actor.Actor())
            return (AShooterCharacter*)Object.Actor.Actor();
    return nullptr;
}

// --- Fils -----------------------------------------------------------------------------------
static bool WireEnds(AActor* Wire, FVector* A, FVector* B)
{
    UObject* First = ReadIf(Wire, "TripWireMesh");
    UObject* Second = ReadIf(Wire, "TripWireEnd");
    if (!First || !Second)
        return false;
    *A = ((USceneComponent*)First)->K2_GetComponentLocation();
    *B = ((USceneComponent*)Second)->K2_GetComponentLocation();
    return IsSane(*A) && IsSane(*B);
}

static bool TraceHit(const FVector& From, const FVector& To, AActor* Ignore, FHitResult* Hit)
{
    TArray<AActor*> Ignored;
    if (Ignore)
        Ignored.Add(Ignore);
    return UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), From, To, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, Hit, true, FLinearColor(), FLinearColor(), 0.f);
}

// Le jeu cree les deux bouts et les relie. S'il en manque un, ou si le fil est nul, le GS les
// place avec la visee du joueur, dans le meme ordre que le blueprint.
static void CheckWire(AShooterPlayerController* PC, FCypher& Cypher)
{
    std::vector<AActor*> Wires;
    for (const FCypherObject& Object : CypherObjects)
        if (Object.Kind == 'W' && Object.Born + 1600 > Cypher.WireAt)
            if (AActor* Wire = Object.Actor.Actor())
                Wires.push_back(Wire);
    float Length = 0.f;
    FVector A, B;
    for (AActor* Wire : Wires)
        if (WireEnds(Wire, &A, &B))
            Length = max(Length, Distance3D(A, B));
    AresLog("[Cypher] fil pose par le jeu: bouts=%d, longueur=%.0f", (int)Wires.size(), Length);
    if (Wires.size() >= 2 && Length > 30.f && Length < 2500.f)
        return;

    AShooterCharacter* Body = PC->CachedShooterCharacter;
    struct { FHitResult One, Two; } Hits{}, Back{};
    const FVector Far(Cypher.Eye.X + Cypher.Way.X * 1000.f, Cypher.Eye.Y + Cypher.Way.Y * 1000.f, Cypher.Eye.Z + Cypher.Way.Z * 1000.f);
    if (!TraceHit(Cypher.Eye, Far, Body, &Hits.One))
    {
        AresLog("[Cypher] ECHEC du fil: pas de mur vise");
        return;
    }
    const FVector P(Hits.One.ImpactPoint.X, Hits.One.ImpactPoint.Y, Hits.One.ImpactPoint.Z);
    const FVector N(Hits.One.ImpactNormal.X, Hits.One.ImpactNormal.Y, Hits.One.ImpactNormal.Z);
    if (!TraceHit(FVector(P.X + N.X * 3.f, P.Y + N.Y * 3.f, P.Z + N.Z * 3.f), FVector(P.X + N.X * 1000.f, P.Y + N.Y * 1000.f, P.Z + N.Z * 1000.f), Body, &Hits.Two))
    {
        AresLog("[Cypher] ECHEC du fil: pas de mur en face");
        return;
    }
    Back.One = Hits.Two;
    Back.Two = Hits.One;
    const FVector Q(Hits.Two.ImpactPoint.X + Hits.Two.ImpactNormal.X * 5.f, Hits.Two.ImpactPoint.Y + Hits.Two.ImpactNormal.Y * 5.f, Hits.Two.ImpactPoint.Z + Hits.Two.ImpactNormal.Z * 5.f);
    AActor* First = Wires.size() > 0 ? Wires[0] : SpawnForSova("GameObject_Gumshoe_E_TripWire_C", P, nullptr);
    AActor* Second = Wires.size() > 1 ? Wires[1] : SpawnForSova("GameObject_Gumshoe_E_TripWire_SecondWire_C", Q, nullptr);
    if (!First || !Second)
        return;
    First->K2_SetActorLocation(P, false, nullptr, true);
    CallWith(First, "SetTripWireLocation", Hits);
    Second->K2_SetActorLocation(Q, false, nullptr, true);
    CallWith(Second, "SetTripWireLocation", Back);
    CallWith(Second, "AuthSetPairedTrap", First);
    CallWith(First, "AuthSetPairedTrap", Second);
    AresLog("[Cypher] fil place par le GS, longueur %.0f", Distance3D(P, Q));
}

static float WireDistance(const FVector& A, const FVector& B, const FVector& Body, float HalfHeight)
{
    const FVector Line(B.X - A.X, B.Y - A.Y, B.Z - A.Z);
    const float Square = max(1.f, Line.X * Line.X + Line.Y * Line.Y + Line.Z * Line.Z);
    float Best = 1e9f;
    for (float Up = -HalfHeight; Up <= HalfHeight; Up += HalfHeight / 4.f)
    {
        const FVector Point(Body.X, Body.Y, Body.Z + Up);
        const float Part = max(0.f, min(1.f, ((Point.X - A.X) * Line.X + (Point.Y - A.Y) * Line.Y + (Point.Z - A.Z) * Line.Z) / Square));
        Best = min(Best, Distance3D(Point, FVector(A.X + Line.X * Part, A.Y + Line.Y * Part, A.Z + Line.Z * Part)));
    }
    return Best;
}

static void DestroyWire(AActor* Wire)
{
    AActor* Other = Wire ? (AActor*)ReadIf(Wire, "PairedTripWire") : nullptr;
    if (Other && !Other->bActorIsBeingDestroyed)
        Other->K2_DestroyActor();
    if (Wire && !Wire->bActorIsBeingDestroyed)
        Wire->K2_DestroyActor();
}

static void TickWire(size_t Index)
{
    AActor* Wire = CypherObjects[Index].Actor.Actor();
    FCypherObject Object = CypherObjects[Index];
    const uint64 Now = GetTickCount64();
    if (Object.CaughtAt) // attrape : retenu 3 s, puis repere et sonne
    {
        const uint64 Time = Now - Object.CaughtAt;
        FBot* Bot = nullptr;
        for (FBot& Entry : Bots)
            if (Entry.Index == Object.Bot && Entry.Pawn && !Entry.bDead)
                Bot = &Entry;
        if (!Bot)
        {
            if (Object.Step < 9)
                AresLog("[Cypher] bot %d mort dans le fil", Object.Bot);
            CypherObjects[Index].Step = 9;
            DestroyWire(Wire);
            return;
        }
        if (Object.Step == 0 && Time > 150)
        {
            CypherObjects[Index].Step = 1;
            if (Wire && !IsSet(Wire, "EnemyInTrap"))
            {
                AresLog("[Cypher] accroche par le GS");
                CallWith(Wire, "ChainActor", Bot->Pawn);
            }
        }
        else if (Object.Step == 1 && Time > 3200)
        {
            CypherObjects[Index].Step = 2;
            const bool bGame = WasRevealed(Bot->Pawn, Object.CaughtAt + 2000);
            AresLog("[Cypher] fin du fil: %s", bGame ? "decharge du jeu" : "decharge du GS");
            if (!bGame && Wire)
                CallSimple(Wire, "AuthChainZap");
        }
        else if (Object.Step == 2 && Time > 3500)
        {
            CypherObjects[Index].Step = 3;
            Bot->DazedUntil = Now + 3000;
            Bot->NextGoal = 0;
            if (!WasRevealed(Bot->Pawn, Object.CaughtAt + 2000))
                Reveal(*Bot, "FXC_Gumshoe_E_ConcussReveal_C", 0.f, "fil");
            if (BodyLife(Bot->Pawn) >= Object.Life - 0.5f)
            {
                AShooterCharacter* Owner = ThrowerOf("GameObject_Gumshoe_", Object.Last);
                HitBot(*Bot, PlayerOf(Owner), Owner ? FindAbility(Owner, "Ability_Gumshoe_E") : nullptr, 5.f, false, Bot->Pawn->K2_GetActorLocation(), FVector(0.f, 0.f, 1.f));
            }
        }
        else if (Object.Step == 3 && Time > 4500)
        {
            CypherObjects[Index].Step = 9;
            DestroyWire(Wire);
        }
        return;
    }
    if (!Wire || Object.UsedAt || !IsSet(Wire, "IsFirstTrap") || GetGameState()->Phase != EAresGamePhase::InRound)
        return;
    if (Object.Step == 0 && Now - Object.Born > 3500) // arme au bout de 1,5 s
    {
        CypherObjects[Index].Step = 1;
        if (!IsSet(Wire, "Armed") && !IsSet(Wire, "EnemyInTrap"))
        {
            AresLog("[Cypher] fil pas arme par le jeu");
            CallSimple(Wire, "AuthArmTrap");
        }
    }
    if (Now - Object.Born < 1500 || (!IsSet(Wire, "Armed") && !IsSet(Wire, "EnemyInTrap") && Now - Object.Born < 4500))
        return;
    FVector A, B;
    if (!WireEnds(Wire, &A, &B))
        return;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead || WireDistance(A, B, Bot.Pawn->K2_GetActorLocation(), Bot.HalfHeight) > 48.f)
            continue;
        AresLog("[Cypher] bot %d dans le fil (arme=%d, deja pris=%d)", Bot.Index, (int)IsSet(Wire, "Armed"), (int)IsSet(Wire, "EnemyInTrap"));
        CypherObjects[Index].CaughtAt = Now;
        CypherObjects[Index].Bot = Bot.Index;
        CypherObjects[Index].Step = 0;
        CypherObjects[Index].Life = BodyLife(Bot.Pawn);
        Bot.HeldUntil = Now + 3200;
        AShooterCharacter* Pawn = Bot.Pawn;
        if (!IsSet(Wire, "EnemyInTrap"))
            CallWith(Wire, "AttemptTrapTrigger", Pawn);
        return;
    }
}

// --- Touche utiliser ------------------------------------------------------------------------
static AAresEquippable* AbilityFor(AShooterCharacter* Character, char Kind)
{
    return FindAbility(Character, Kind == 'C' ? "Ability_Gumshoe_4" : Kind == 'W' ? "Ability_Gumshoe_E" : "Ability_Gumshoe_Q_Camera");
}

static void PressCypherUse(AShooterPlayerController* PC, FCypher& Cypher)
{
    auto It = UsePressedAt.find(PC);
    if (It == UsePressedAt.end() || Cypher.UseSeen == It->second)
        return;
    Cypher.UseSeen = It->second;
    const EAresGamePhase Phase = GetGameState()->Phase;
    const bool bBuy = Phase == EAresGamePhase::RoundStarting;
    if (IsPlayerDead(PC) || Plant.Start || Cypher.PilotAt || (!bBuy && Phase != EAresGamePhase::InRound))
        return;
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    const FVector Eye = EyeOf(Body), Way = LookOf(PC->GetControlRotation());
    int Best = -1;
    float BestScore = 1.f;
    for (size_t i = 0; i < CypherObjects.size(); i++)
    {
        FCypherObject& Object = CypherObjects[i];
        AActor* Actor = Object.Actor.Actor();
        if (!Actor || Object.UsedAt || Object.CaughtAt || (Object.Kind != 'C' && Object.Kind != 'W' && Object.Kind != 'Q'))
            continue;
        if (Object.Kind == 'C' && GetTickCount64() - Object.MovedAt < 250) // encore en vol
            continue;
        FVector At = Actor->K2_GetActorLocation(), End;
        if (Object.Kind == 'W')
            WireEnds(Actor, &At, &End);
        const float Distance = Distance3D(Eye, At);
        const float Reach = Object.Kind == 'W' ? 2700.f : Object.Kind == 'Q' ? 2500.f : bBuy ? 400.f : 1e6f;
        const float Along = (At.X - Eye.X) * Way.X + (At.Y - Eye.Y) * Way.Y + (At.Z - Eye.Z) * Way.Z;
        if (Distance > Reach || Along <= 0.f)
            continue;
        const FVector On(Eye.X + Way.X * Along, Eye.Y + Way.Y * Along, Eye.Z + Way.Z * Along);
        const float Score = Distance3D(On, At) / (30.f + Along * 0.055f); // environ 3 degres, comme le jeu
        if (Score >= BestScore)
            continue;
        if (Object.Kind != 'C' && Distance > 60.f)
        {
            const float Part = (Distance - 25.f) / Distance;
            if (!IsClear(Eye, FVector(Eye.X + (At.X - Eye.X) * Part, Eye.Y + (At.Y - Eye.Y) * Part, Eye.Z + (At.Z - Eye.Z) * Part), Body, Actor))
                continue;
        }
        Best = (int)i;
        BestScore = Score;
    }
    if (Best < 0)
        return;
    FCypherObject& Object = CypherObjects[Best];
    AActor* Actor = Object.Actor.Actor();
    UResourceComponent* Charges = ChargesOf(AbilityFor(Body, Object.Kind));
    Object.UsedAt = GetTickCount64();
    Object.bPickup = Object.Kind != 'C' || bBuy;
    Object.Charges = Charges ? Charges->AuthResourceAmount : 0;
    Cypher.ScanUntil = Object.UsedAt + 3000;
    AresLog("[Cypher] touche utiliser sur %s: %s", Actor->GetName().c_str(), Object.bPickup ? "reprise" : "cage declenchee");
    UActorComponent* Component = Actor->GetComponentByClass(UUsableComponent::StaticClass());
    UUsableComponent* Usable = Component ? Component->Cast<UUsableComponent>() : nullptr;
    UInteractableUserComponent* User = GetUser(Body);
    if (Usable && User)
        Broadcast(&Usable->OnUseSuccessful, &User); // le blueprint fait la suite
    else
        AresLog("[Cypher] utilisable=%s utilisateur=%s", NameOf(Usable).c_str(), NameOf(User).c_str());
}

static void FinishUse(const FCypherObject& Object)
{
    AActor* Actor = Object.Actor.Actor();
    if (!Object.bPickup) // la cage doit s'ouvrir
    {
        bool bOpen = false;
        for (const FCypherObject& Zone : CypherObjects)
            bOpen |= Zone.Kind == 'Z' && Zone.Born >= Object.UsedAt && Distance3D(Zone.Last, Object.Last) < 300.f;
        if (!bOpen)
            SpawnForSova("Zone_Gumshoe_4_Cage_C", Object.Last, nullptr);
        if (Actor)
        {
            if (!bOpen)
                CallSimple(Actor, "DisarmProjectile"); // sinon il ouvrirait une deuxieme cage
            Actor->K2_DestroyActor();
        }
        AresLog("[Cypher] cage ouverte par %s", bOpen ? "le jeu" : "le GS");
        return;
    }
    if (Actor)
    {
        if (Object.Kind == 'C')
            CallSimple(Actor, "DisarmProjectile");
        if (Object.Kind == 'W')
            DestroyWire(Actor);
        else
            Actor->K2_DestroyActor();
    }
    AShooterCharacter* Owner = ThrowerOf("_Gumshoe_", Object.Last);
    UResourceComponent* Charges = Owner ? ChargesOf(AbilityFor(Owner, Object.Kind)) : nullptr;
    const bool bGame = Charges && Charges->AuthResourceAmount > Object.Charges;
    if (Charges && !bGame && (Object.Kind != 'Q' || GetGameState()->Phase == EAresGamePhase::RoundStarting)) // camera : 15 s d'attente
        SetCharges(Charges, Object.Charges + 1);
    AresLog("[Cypher] objet %c repris par %s, charges=%d", Object.Kind, !Actor && bGame ? "le jeu" : "le GS", Charges ? Charges->AuthResourceAmount : -1);
}

static void TickCypherObjects()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < CypherObjects.size();)
    {
        AActor* Actor = CypherObjects[i].Actor.Actor();
        if (Actor && CypherObjects[i].Kind == 'C')
        {
            const FVector At = Actor->K2_GetActorLocation();
            if (Distance3D(At, CypherObjects[i].Last) > 1.f)
                CypherObjects[i].MovedAt = Now;
            CypherObjects[i].Last = At;
        }
        if (CypherObjects[i].Kind == 'W')
            TickWire(i);
        const FCypherObject Object = CypherObjects[i];
        bool bKeep = Object.Actor.Actor() != nullptr;
        if (Object.Kind == 'W' && Object.CaughtAt && Object.Step < 9)
            bKeep = true; // la suite ne depend plus du fil
        if (Object.UsedAt)
        {
            bKeep = Now - Object.UsedAt < (Object.bPickup && Object.Kind != 'C' ? 2600ull : 450ull);
            if (!bKeep)
                FinishUse(Object);
        }
        else if (Object.Kind == 'Z' && Actor && Now - Object.Born > 9500) // 0,75 + 6 + 0,5 s
        {
            AresLog("[Cypher] cage refermee par le GS");
            Actor->K2_DestroyActor();
            bKeep = false;
        }
        else if (Object.Kind == 'D' && Actor)
        {
            FBot* Bot = BotOf(Actor->Owner);
            if ((!Bot && Now - Object.Born > 300) || Now - Object.Born > 9000) // il l'arrache
            {
                Actor->K2_DestroyActor();
                bKeep = false;
            }
            else if (Bot && Now - Object.Born >= 2000ull * Object.Step + 300ull)
            {
                ++CypherObjects[i].Step;
                if (!WasRevealed(Bot->Pawn, Now - 700))
                    Reveal(*Bot, "FXC_Gumshoe_Q_RevealLocation_C", 0.f, "flechette de la camera");
            }
        }
        if (bKeep)
            ++i;
        else
            CypherObjects.erase(CypherObjects.begin() + i);
    }
}

// --- Camera ---------------------------------------------------------------------------------
static void LeaveCamera(AShooterPlayerController* PC, FCypher& Cypher, const char* Why)
{
    AresLog("[Cypher] sortie de la camera (%s)", Why);
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    AActor* Camera = Cypher.Camera.Actor();
    if (Camera && PC->Pawn == Camera) // le blueprint d'abord : il rend l'angle de vue
        if (UObject* Component = ReadIf(Camera, "PossessableActorComponent"))
            CallSimple(Component, "Unpossess");
    if (PC->Pawn != Body && Body && !Body->bActorIsBeingDestroyed)
        PC->Possess(Body);
    PC->CachedShooterCharacter = Body;
    ShowPawn(PC);
    Body->ForceNetUpdate();
    AresLog("[Cypher] corps repris: %d, camera gardee: %d", (int)(PC->Pawn == Body), (int)(Cypher.Camera.Actor() != nullptr));
    Cypher.PilotAt = Cypher.PossessAt = Cypher.LeaveAt = Cypher.DartAt = 0;
    Cypher.LeftAt = GetTickCount64();
}

static void CameraDart(AShooterPlayerController* PC, FCypher& Cypher)
{
    for (const FCypherObject& Object : CypherObjects)
        if (Object.Kind == 'D' && Object.Born + 600 > Cypher.DartAt)
            return; // le jeu l'a deja plantee
    FBot* Best = AimedBot(Cypher.DartEye, Cypher.DartWay, Cypher.Camera.Actor());
    AresLog("[Cypher] flechette tiree: %s", Best ? "touche (GS)" : "rate");
    if (Best)
        SpawnForSova("GameObject_RemovableObject_GumshoeTrackingDart_C", Best->Pawn->K2_GetActorLocation(), Best->Pawn);
}

static void TickCamera(AShooterPlayerController* PC, FCypher& Cypher)
{
    const uint64 Now = GetTickCount64();
    const EAresGamePhase Phase = GetGameState()->Phase;
    const bool bPiloting = IsCamera(PC->Pawn);
    const bool bActive = (Phase == EAresGamePhase::InRound || Phase == EAresGamePhase::RoundStarting) && !IsPlayerDead(PC);
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    if (bPiloting && !Cypher.PilotAt)
    {
        AShooterCharacter* Camera = (AShooterCharacter*)PC->Pawn;
        Cypher.PilotAt = Now;
        Cypher.PossessAt = Cypher.LeaveAt = 0;
        Cypher.bKeyUp = false;
        Cypher.BodyLife = BodyLife(Body);
        Cypher.Camera = FKept(Camera);
        AddCypherObject(Camera, 'Q');
        const FRotator Facing = Camera->K2_GetActorRotation(), Look = PC->GetControlRotation();
        AresLog("[Cypher] camera prise en main: %s, angle camera=%.0f joueur=%.0f", Camera->GetName().c_str(), Facing.Yaw, Look.Yaw);
        ShowPawn(PC);
        EquipDrone(Camera, "Ability_Gumshoe_Q_Camera_Dart");
        if (fabsf(TurnTo(0.f, Look.Yaw - Facing.Yaw, 180.f)) > 90.f) // sinon elle regarde dans le mur
        {
            PC->SetControlRotation(Facing);
            PC->ClientSetRotation(Facing, false);
        }
    }
    if (Cypher.PilotAt)
    {
        const bool bKey = bPiloting && IsKeyDown(GetInput((AShooterCharacter*)PC->Pawn), kCameraKey);
        if (!bKey)
            Cypher.bKeyUp = true;
        else if (Cypher.bKeyUp && !Cypher.LeaveAt)
            Cypher.LeaveAt = Now + 450; // le temps que le jeu le fasse
        if (!bActive)
            LeaveCamera(PC, Cypher, "manche finie ou joueur mort");
        else if (!bPiloting)
            LeaveCamera(PC, Cypher, "rendue par le jeu");
        else if (!Cypher.Camera.Actor())
            LeaveCamera(PC, Cypher, "detruite");
        else if (BodyLife(Body) < Cypher.BodyLife - 0.5f)
            LeaveCamera(PC, Cypher, "corps blesse");
        else if (Cypher.LeaveAt && Now >= Cypher.LeaveAt)
            LeaveCamera(PC, Cypher, "touche");
        else if (Cypher.DartAt && Now >= Cypher.DartAt)
        {
            CameraDart(PC, Cypher);
            Cypher.DartAt = 0;
        }
        return;
    }
    if (Cypher.PossessAt && Now >= Cypher.PossessAt)
    {
        Cypher.PossessAt = 0;
        AShooterCharacter* Camera = FindCamera();
        if (!bActive || !Camera)
            return;
        AresLog("[Cypher] camera prise en main par le GS");
        PC->Possess(Camera);
        PC->CachedShooterCharacter = Body;
        if (PC->Pawn != Camera)
            AresLog("[Cypher] ECHEC: la camera ne se laisse pas conduire");
        return;
    }

    // Sans camera posee, la charge revient 15 s apres.
    static uint64 Next = 0;
    if (Now < Next)
        return;
    Next = Now + 300;
    AAresEquippable* Item = FindAbility(Body, "Ability_Gumshoe_Q_Camera");
    UResourceComponent* Charges = ChargesOf(Item);
    AShooterCharacter* Camera = FindCamera();
    if (UObject** Known = Camera ? ValueOf<UObject*>(Item, "SpawnedCamera") : nullptr)
        if (!*Known)
        {
            *Known = Camera; // sinon la touche ne la retrouve pas
            AresLog("[Cypher] camera rendue a son sort");
        }
    if (!Charges || Camera || Charges->AuthResourceAmount > 0)
        Cypher.NoCameraAt = 0;
    else if (!Cypher.NoCameraAt)
        Cypher.NoCameraAt = Now;
    else if (Now - Cypher.NoCameraAt > 17000 && Phase == EAresGamePhase::InRound)
    {
        SetCharges(Charges, 1);
        AresLog("[Cypher] camera rendue par le GS");
        Cypher.NoCameraAt = 0;
    }
}

// La camera detruite laisse le joueur sans personnage : GetPlayers ne le voit plus.
static void RescueCameras()
{
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->NetDriver)
        return;
    for (UNetConnection* Connection : World->NetDriver->ClientConnections)
    {
        AShooterPlayerController* PC = Connection && Connection->PlayerController ? Connection->PlayerController->Cast<AShooterPlayerController>() : nullptr;
        auto It = Cyphers.find(PC);
        if (!PC || It == Cyphers.end() || !It->second.PilotAt || (PC->Pawn && !PC->Pawn->bActorIsBeingDestroyed))
            continue;
        AShooterPlayerState* State = GetShooterState(PC);
        AShooterCharacter* Body = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
        if (!Body || Body->bActorIsBeingDestroyed || IsDrone(Body))
            continue;
        PC->CachedShooterCharacter = Body;
        LeaveCamera(PC, It->second, "detruite par le jeu");
    }
}

// --- Ultime ---------------------------------------------------------------------------------
static void BeginCypherUltimate(AShooterPlayerController* PC, FCypher& Cypher, bool bGame)
{
    const uint64 Now = GetTickCount64();
    if (Now - Cypher.UltAt < 9000)
        return;
    Cypher.UltAt = Now;
    Cypher.RevealAt = Now + (bGame ? 5000 : 3500); // vol du chapeau, puis 2 s d'interrogatoire
    AresLog("[Cypher] ultime lance par %s", bGame ? "le jeu" : "le GS");
    SpendOmenUltimate(PC);
    if (bGame)
        return;
    UClass* Cast = ClassNamed("FXC_Gumshoe_X_Cast_C");
    const std::string Path = Cast && Cast->Outer ? Cast->Outer->Name.GetRawString() : "";
    if (!Path.empty())
        SendPawnEffect(PC->CachedShooterCharacter, std::wstring(Path.begin(), Path.end()), nullptr, nullptr);
}

static void TickCypherUltimate(AShooterPlayerController* PC, FCypher& Cypher)
{
    const uint64 Now = GetTickCount64();
    const bool bActive = GetGameState()->Phase == EAresGamePhase::InRound;
    if (Cypher.RevealAt && Now >= Cypher.RevealAt)
    {
        Cypher.RevealAt = 0;
        for (FBot& Bot : Bots)
        {
            if (!bActive || !Bot.Pawn || Bot.bDead)
                continue;
            if (WasRevealed(Bot.Pawn, Cypher.UltAt + 500))
                AresLog("[Cypher] bot %d repere par le jeu", Bot.Index);
            else
                Reveal(Bot, "FXC_Gumshoe_X_RevealLocation_C", 0.f, "ultime");
        }
    }
    const bool bKey = !Cypher.PilotAt && IsKeyDown(GetInput(PC->CachedShooterCharacter), kUltimateKey);
    if (bKey && !Cypher.bUltKey)
        Cypher.UltKeyAt = Now;
    Cypher.bUltKey = bKey;
    if (!Cypher.UltKeyAt || Now - Cypher.UltKeyAt < 500)
        return;
    const uint64 KeyAt = Cypher.UltKeyAt;
    Cypher.UltKeyAt = 0;
    UResourceComponent* Points = GetUltimate(PC);
    if (Cypher.UltAt >= KeyAt || !bActive || IsPlayerDead(PC) || !Points || Points->AuthResourceAmount <= 0)
        return;
    // Le jeu n'a pas trouve de cadavre : meme recherche ici (12 m, 30 degres, 20 s).
    const FVector Eye = EyeOf(PC->CachedShooterCharacter);
    const float Yaw = PC->GetControlRotation().Yaw * 0.01745329f;
    bool bFound = false;
    for (const FCorpse& Corpse : Corpses)
    {
        AActor* Pawn = Corpse.Pawn.Actor();
        if (!Pawn || Now - Corpse.At > 20000)
            continue;
        const FVector At = Pawn->K2_GetActorLocation();
        const float Distance = Distance2D(Eye, At);
        const float Front = Distance > 100.f ? ((At.X - Eye.X) * cosf(Yaw) + (At.Y - Eye.Y) * sinf(Yaw)) / Distance : 1.f;
        bFound |= Distance3D(Eye, At) < 1250.f && Front > 0.86f && IsClear(Eye, At, PC->CachedShooterCharacter, Pawn);
    }
    bool bEnemies = false;
    for (const FBot& Bot : Bots)
        bEnemies |= Bot.Pawn && !Bot.bDead;
    AresLog("[Cypher] touche ultime: cadavre a portee=%d, ennemis en vie=%d", (int)bFound, (int)bEnemies);
    if (bFound && bEnemies)
        BeginCypherUltimate(PC, Cypher, false);
    else
        UltimateUsed[PC] = false; // appui sans cadavre : les points restent
}

static void TickCorpses()
{
    for (FBot& Bot : Bots)
    {
        if (!Bot.bDead || !Bot.Pawn || Bot.Pawn->bActorIsBeingDestroyed)
            continue;
        bool bKnown = false;
        for (const FCorpse& Corpse : Corpses)
            bKnown |= Corpse.Pawn.Object == Bot.Pawn;
        if (bKnown)
            continue;
        Corpses.push_back({ FKept(Bot.Pawn), GetTickCount64() });
        OpenCorpse(Bot.Pawn);
        Bot.Pawn->ForceNetUpdate();
    }
}

// --- Boucle ---------------------------------------------------------------------------------
static void HandleCypherEvent(const FSovaEvent& Event)
{
    AAresEquippable* Item = (AAresEquippable*)Event.Item.Actor();
    if (!Item)
        return;
    const std::string Name = Item->GetName();
    const bool bOnCamera = Name.find("Ability_Gumshoe_Q_Camera_Dart") == 0 || Name.find("Ability_Gumshoe_Q_Unpossess") == 0;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!(bOnCamera ? IsCamera(PC->Pawn) : OwnsItem(PC->CachedShooterCharacter, Item)))
            continue;
        FCypher& Cypher = Cyphers[PC];
        Cypher.ScanUntil = max(Cypher.ScanUntil, Event.At + 8000);
        static int Lines = 0;
        if (Lines++ < 500)
            AresLog("[Cypher] %s: %s", Name.c_str(), Event.State.c_str());
        if (IsPlayerDead(PC))
            return;
        if (Name.find("Ability_Gumshoe_Q_Camera_Dart") == 0)
        {
            if (Event.State == "ProjectileThrowState")
            {
                Cypher.DartAt = Event.At + 400;
                Cypher.DartEye = PC->Pawn->K2_GetActorLocation();
                Cypher.DartWay = LookOf(PC->GetControlRotation());
            }
        }
        else if (Name.find("Ability_Gumshoe_Q_Unpossess") == 0)
        {
            if (Event.State.find("UnpossessSelf") == 0 && Cypher.PilotAt)
                Cypher.LeaveAt = Event.At + 200;
        }
        else if (Name.find("Ability_Gumshoe_Q_Camera") == 0)
        {
            const bool bEnter = Event.State.find("PossessContextActor") == 0 || Event.State.find("TestBranch_HasCharge") == 0;
            if (bEnter && !Cypher.PilotAt && FindCamera() && Event.At - Cypher.LeftAt > 800)
                Cypher.PossessAt = Event.At + 600;
        }
        else if (Name.find("Ability_Gumshoe_E") == 0)
        {
            if (Event.State == "ConsumeResourcesState")
            {
                Cypher.WireAt = Event.At + 900;
                Cypher.Eye = EyeOf(PC->CachedShooterCharacter);
                Cypher.Way = LookOf(PC->GetControlRotation());
            }
        }
        else if (Name.find("Ability_Gumshoe_X") == 0 && Event.State == "ConsumeResourcesState")
            BeginCypherUltimate(PC, Cypher, true);
        return;
    }
}

static void TickCypher()
{
    RescueCameras();
    const std::vector<FSovaEvent> Events = std::move(CypherEvents);
    CypherEvents.clear();
    for (const FSovaEvent& Event : Events)
        HandleCypherEvent(Event);

    const uint64 Now = GetTickCount64();
    bool bScan = false, bAny = false;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!IsCypher(PC->CachedShooterCharacter))
            continue;
        bAny = true;
        bScan |= Now < Cyphers[PC].ScanUntil;
    }
    if (!bAny)
        return;
    if (bScan)
        FindCypherObjects();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!IsCypher(PC->CachedShooterCharacter))
            continue;
        FCypher& Cypher = Cyphers[PC];
        if (Cypher.WireAt && Now >= Cypher.WireAt)
        {
            CheckWire(PC, Cypher);
            Cypher.WireAt = 0;
        }
        PressCypherUse(PC, Cypher);
        TickCamera(PC, Cypher);
        TickCypherUltimate(PC, Cypher);
    }
    TickCypherObjects();
    TickCorpses();
}

static void ResetCypher(bool bNewRound) // debut de manche, ou erreur
{
    if (bNewRound) // d'abord rendre leur corps aux joueurs
        for (AShooterPlayerController* PC : GetPlayers())
        {
            auto It = Cyphers.find(PC);
            if (It != Cyphers.end() && It->second.PilotAt)
                LeaveCamera(PC, It->second, "nouvelle manche");
        }
    const std::vector<FCypherObject> Old = std::move(CypherObjects);
    CypherObjects.clear();
    CypherEvents.clear();
    Corpses.clear();
    if (bNewRound)
        for (const FCypherObject& Object : Old)
            if (AActor* Actor = Object.Actor.Actor())
            {
                if (Object.Kind == 'C')
                    CallSimple(Actor, "DisarmProjectile");
                Actor->K2_DestroyActor();
            }
    for (auto& Pair : Cyphers)
    {
        FCypher& Cypher = Pair.second;
        Cypher.WireAt = Cypher.PossessAt = Cypher.DartAt = Cypher.RevealAt = Cypher.UltKeyAt = Cypher.NoCameraAt = 0;
    }
}

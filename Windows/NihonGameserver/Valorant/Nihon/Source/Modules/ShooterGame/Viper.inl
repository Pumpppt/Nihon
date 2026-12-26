// Viper (Pandemic), inclus par Abilities.inl, apres Clay.inl.
//
// Le jeu lance les projectiles, dessine le nuage et le mur, et gere les etats des sorts. Le GS
// calcule le poison, la vue des bots, la reprise du nuage, et prend le relais quand le jeu ne va
// pas au bout (carburant, activation, ultime). L'acide passe par les feux au sol (Fires).

static const float kCloudRadius = 430.f;
static const float kPoisonPerSecond = 20.f, kPoisonHeal = 15.f; // Comp_Pandemic_DOT_BuffHandler
static const float kFuelDrain = 0.066667f, kFuelGain = 0.05f, kFuelNeeded = 0.2f;

struct FViperCell { FVector At; float Reach; };

struct FViperThing
{
    FKept Actor;
    char Kind = 0; // G grenade du nuage, C nuage, E projectile du mur, W mur, X ultime
    FVector At;
    uint64 Born = 0, MovedAt = 0, OnAt = 0, OffAt = 0, UsedAt = 0;
    bool bOn = false, bReady = false, bSpawned = false, bEnding = false, bChecked = false, bGame = false;
    int Charges = 0;
    FWallZone Wall;
    std::vector<FViperCell> Cells;
    float Outside = 0.f;
};
static std::vector<FViperThing> ViperThings;
static std::vector<FSovaEvent> ViperEvents;
static std::unordered_map<UObject*, std::string> ViperStates; // dernier etat de chaque sort
static std::unordered_map<AActor*, float> Poisoned;           // vie retiree, rendue ensuite

struct FViper
{
    uint64 ScanUntil = 0, UseSeen = 0;
    uint64 WallAt = 0, WallFrom = 0, UltAt = 0, UltFrom = 0, FreeUltAt = 0;
    bool bKeys[2] = {}, bBefore[2] = {}, bSpent = true, bWasDead = false;
    uint64 CheckAt[2] = {};
    float Fuel = -1.f;
    uint64 FuelAt = 0, FuelTold = 0;
    bool bOwnFuel = false;
    uint64 RestAt = 0; // seconde remise au repos des sorts, en debut de manche
};
static std::unordered_map<AShooterPlayerController*, FViper> Vipers;

static bool IsViper(AShooterCharacter* Character) { return Character && Character->Class->GetName().find("Pandemic") == 0; }

static void OnViperState(UObject* Ability, UObject* State) // Sova.inl
{
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    ViperStates[Ability] = Name;
    if (!ViperEvents.empty() && ViperEvents.back().Item.Object == Ability && ViperEvents.back().State == Name && Now - ViperEvents.back().At < 60)
        return;
    if (ViperEvents.size() < 100)
        ViperEvents.push_back({ FKept(Ability), Name, Now });
}

static bool IsRunning(AActor* Actor) { return IsSet(PartOf(Actor, "ActivatableActorComponent_C"), "IsActivated"); }

// Le jeu garde le mur et la fumee d'une manche a l'autre ; ici ils disparaissent. Les sorts
// repartent donc de leur etat de repos, comme quand le jeu rend la grenade pendant l'achat.
static void RestViper(AShooterCharacter* Character, const char* Who)
{
    static const char* const Parts[3][2] = { { "Ability_Pandemic_4", "ProjectileHasStopped" }, { "Ability_Pandemic_E", "ProjectileHasBeenDestroyed" }, { "Ability_Pandemic_X", nullptr } };
    for (const auto& Part : Parts)
    {
        AAresEquippable* Item = FindAbility(Character, Part[0]);
        UEquippableStateMachineComponent* Machine = Item ? Item->EquippableStateMachine : nullptr;
        UStateComponent* State = Machine ? Machine->GetCurrentState() : nullptr;
        if (!State || Character->Inventory->CurrentEquippable == Item) // en main : on n'y touche pas
            continue;
        const uint8 bNo = 0;
        if (Part[1])
            CallWith(ReadIf(Item, Part[1]), "SetBranchBool", bNo);
        UStateComponent* Rest = Machine->GetInactiveState();
        if (!Rest || State == Rest || !State->IsA(UScriptStateComponent::StaticClass()))
            continue;
        const std::string Before = State->GetName();
        ((UScriptStateComponent*)State)->GoToState(Rest, 0.f);
        AresLog("[Viper] %s remis au repos (%s): %s -> %s", Part[0], Who, Before.c_str(), NameOf(Machine->GetCurrentState()).c_str());
    }
}

static void SetRunning(AActor* Actor, bool bOn, AShooterCharacter* By)
{
    UObject* Who = By;
    CallWith(PartOf(Actor, "ActivatableActorComponent_C"), bOn ? "AuthActivate" : "AuthDeactivate", Who);
}

// --- Forme de l'ultime ------------------------------------------------------------------------
// 65 cases de 2 m au plus, qui s'etalent depuis le centre sans traverser les murs. Le serveur et
// le client font le meme calcul.
static std::vector<FViperCell> SpreadCells(const FVector& Where, AActor* Ignored)
{
    static const float Size = 200.f;
    std::vector<FViperCell> Done, Open;
    std::unordered_map<int, bool> Seen;
    FVector Floor, Center = Where;
    if (FindFloor(FVector(Where.X, Where.Y, Where.Z), Ignored, nullptr, Floor))
        Center = Floor;
    Open.push_back({ Center, 0.f });
    Seen[0] = true;
    while (!Open.empty() && Done.size() < 65)
    {
        size_t Best = 0;
        for (size_t i = 1; i < Open.size(); i++)
            if (Open[i].Reach < Open[Best].Reach)
                Best = i;
        const FViperCell Cell = Open[Best];
        Open.erase(Open.begin() + Best);
        Done.push_back(Cell);
        for (int Side = 0; Side < 4; Side++)
        {
            const float X = Cell.At.X + (Side == 0 ? Size : Side == 1 ? -Size : 0.f), Y = Cell.At.Y + (Side == 2 ? Size : Side == 3 ? -Size : 0.f);
            const int Key = (int)lroundf((X - Center.X) / Size) * 1000 + (int)lroundf((Y - Center.Y) / Size);
            if (Seen[Key])
                continue;
            if (!FindFloor(FVector(X, Y, Cell.At.Z + 60.f), Ignored, nullptr, Floor) || Floor.Z > Cell.At.Z + 200.f || Floor.Z < Cell.At.Z - 350.f)
                continue;
            const float High = max(Cell.At.Z, Floor.Z) + 120.f;
            if (!IsClear(FVector(Cell.At.X, Cell.At.Y, High), FVector(X, Y, High), Ignored, nullptr))
                continue;
            Seen[Key] = true;
            Open.push_back({ Floor, Cell.Reach + Distance2D(Center, Floor) * 0.5f + 100.f });
        }
    }
    return Done;
}

static float CloudReach(const FViperThing& Thing) // il s'etale pendant 5 s, apres 1 s
{
    const uint64 Age = GetTickCount64() - Thing.Born;
    if (Age < 1000 || Thing.bEnding || Thing.Cells.empty())
        return -1.f;
    return Thing.Cells.back().Reach * min(1.f, 0.2f + (Age - 1000) / 5000.f);
}

static bool InCells(const FViperThing& Thing, const FVector& At)
{
    const float Reach = CloudReach(Thing);
    for (const FViperCell& Cell : Thing.Cells)
        if (Cell.Reach <= Reach && fabsf(At.X - Cell.At.X) <= 110.f && fabsf(At.Y - Cell.At.Y) <= 110.f && At.Z > Cell.At.Z - 60.f && At.Z < Cell.At.Z + 420.f)
            return true;
    return false;
}

// --- Zones ------------------------------------------------------------------------------------
static bool CloudIsUp(const FViperThing& Thing)
{
    return Thing.Kind == 'C' && Thing.Actor.Actor() && !Thing.bEnding && GetTickCount64() - Thing.Born > 900;
}

static bool ScreenIsUp(const FViperThing& Thing)
{
    return Thing.Kind == 'W' && Thing.bOn && Thing.Wall.Points.size() > 1 && GetTickCount64() - Thing.OnAt > 1300;
}

static bool InPoison(const FVector& At)
{
    for (const FViperThing& Thing : ViperThings)
    {
        if (CloudIsUp(Thing) && Distance3D(At, Thing.At) < kCloudRadius)
            return true;
        if (ScreenIsUp(Thing) && WallDistance(Thing.Wall, At) < 65.f)
            return true;
        if (Thing.Kind == 'X' && InCells(Thing, At))
            return true;
    }
    return false;
}

static bool ViperBlocks(const FVector& From, const FVector& To) // Bots.inl, vue des bots
{
    const float X = To.X - From.X, Y = To.Y - From.Y, Z = To.Z - From.Z, Length = max(1.f, sqrtf(X * X + Y * Y + Z * Z));
    for (const FViperThing& Thing : ViperThings)
    {
        if (CloudIsUp(Thing))
        {
            if (Length < 300.f && Distance3D(From, Thing.At) < kCloudRadius && Distance3D(To, Thing.At) < kCloudRadius)
                continue; // de pres, dans le nuage, on se voit
            const float Part = max(0.f, min(1.f, ((Thing.At.X - From.X) * X + (Thing.At.Y - From.Y) * Y + (Thing.At.Z - From.Z) * Z) / (Length * Length)));
            if (Distance3D(FVector(From.X + X * Part, From.Y + Y * Part, From.Z + Z * Part), Thing.At) < kCloudRadius - 20.f)
                return true;
        }
        else if (ScreenIsUp(Thing))
        {
            auto Side = [](const FVector& A, const FVector& B, const FVector& C) { return (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X); };
            for (size_t i = 1; i < Thing.Wall.Points.size(); i++)
            {
                const FVector &A = Thing.Wall.Points[i - 1], &B = Thing.Wall.Points[i];
                if (Distance2D(A, B) < 600.f && Side(From, To, A) * Side(From, To, B) < 0.f && Side(A, B, From) * Side(A, B, To) < 0.f)
                    return true;
            }
        }
        else if (Thing.Kind == 'X' && CloudReach(Thing) > 0.f)
        {
            float Deep = 0.f;
            for (float Done = 0.f; Done < Length && Deep < 400.f; Done += 100.f)
                if (InCells(Thing, FVector(From.X + X * Done / Length, From.Y + Y * Done / Length, From.Z + Z * Done / Length)))
                    Deep += 100.f;
            if (Deep >= 400.f)
                return true;
        }
    }
    return false;
}

static void TickPoison()
{
    static uint64 Next = 0;
    const uint64 Now = GetTickCount64();
    if (Now < Next || (ViperThings.empty() && Poisoned.empty()))
        return;
    Next = Now + 100;
    if (GetGameState()->Phase != EAresGamePhase::InRound)
        return;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        UDamageSectionComponent* Health = GetSection(Bot.Pawn, EDamageSectionType::Health);
        if (!Health || Health->Life <= 0.f)
            continue;
        const bool bIn = InPoison(Bot.Pawn->K2_GetActorLocation());
        auto It = Poisoned.find(Bot.Pawn);
        if (!bIn && It == Poisoned.end())
            continue;
        if (bIn)
        {
            const float Take = min(kPoisonPerSecond * 0.1f, Health->Life - 2.f); // le poison affaiblit, il ne tue pas
            if (It == Poisoned.end())
                AresLog("[Viper] bot %d dans le poison, vie %.0f", Bot.Index, Health->Life);
            if (Take > 0.f)
                SetLife(Health, Health->Life - Take);
            Poisoned[Bot.Pawn] += max(0.f, Take);
            Bot.NearsightUntil = max(Bot.NearsightUntil, Now + 300);
        }
        else
        {
            const float Give = min(kPoisonHeal * 0.1f, It->second);
            SetLife(Health, min(Health->MaximumLife, Health->Life + Give));
            It->second -= Give;
            if (It->second <= 0.01f)
                Poisoned.erase(It);
        }
        Bot.Pawn->ForceNetUpdate();
    }
}

// --- Objets ----------------------------------------------------------------------------------
static void AddViperThing(AActor* Actor, char Kind)
{
    for (const FViperThing& Known : ViperThings)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FViperThing Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.At = Actor->K2_GetActorLocation();
    Fresh.Born = Fresh.MovedAt = GetTickCount64();
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(Actor->Class->GetName(), Fresh.At);
    Actor->bAlwaysRelevant = true;
    if (Kind == 'X')
    {
        const FVector* Center = ValueOf<FVector>(Actor, "PatchCenter");
        if (Center && (Center->X != 0.f || Center->Y != 0.f))
            Fresh.At = *Center;
        Fresh.Cells = SpreadCells(Fresh.At, Actor);
    }
    AresLog("[Viper] %c %s en (%.0f %.0f %.0f), lanceur=%s, cases=%d", Kind, Actor->GetName().c_str(), Fresh.At.X, Fresh.At.Y, Fresh.At.Z, NameOf(Actor->Instigator).c_str(), (int)Fresh.Cells.size());
    ViperThings.push_back(Fresh);
}

static void FindViperThings()
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 60;
    static std::unordered_map<UClass*, char> Kinds;
    auto Look = [](AActor* Actor) {
        auto It = Kinds.find(Actor->Class);
        if (It == Kinds.end())
        {
            const std::string Class = Actor->Class->GetName();
            const char Kind = Class.find("Projectile_Pandemic_4_") == 0 ? 'G' : Class.find("GameObject_Pandemic_4_SmokeZone") == 0 ? 'C'
                : Class.find("Projectile_Pandemic_E_SmokeScreen_NoCollision") == 0 ? 'E' : Class.find("GameObject_Pandemic_E_") == 0 ? 'W' : Class.find("Patch_Pandemic_X_") == 0 ? 'X' : 0;
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddViperThing(Actor, It->second);
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
    for (ACellularPatch* Patch : GetObjectsOfClass<ACellularPatch>())
        Look(Patch);
}

static FViperThing* LastThing(char Kind)
{
    for (size_t i = ViperThings.size(); i-- > 0;)
        if (ViperThings[i].Kind == Kind && ViperThings[i].Actor.Actor())
            return &ViperThings[i];
    return nullptr;
}

static void EndCloud(const FVector& Near)
{
    for (FViperThing& Thing : ViperThings)
        if (Thing.Kind == 'C' && !Thing.bEnding && Distance3D(Thing.At, Near) < 200.f)
            if (AActor* Actor = Thing.Actor.Actor())
            {
                if (!CallSimple(Actor, "Multicast Destroy Smoke"))
                    CallSimple(Actor, "DestroySmoke");
                Thing.bEnding = true;
                Thing.OffAt = GetTickCount64();
            }
}

static void EndPatch(FViperThing& Thing, const char* Why)
{
    AActor* Actor = Thing.Actor.Actor();
    if (Thing.bEnding || !Actor)
        return;
    Thing.bEnding = true;
    Thing.OffAt = GetTickCount64();
    CallSimple(Actor, "AuthStartContraction");
    AresLog("[Viper] fin de l'ultime: %s", Why);
}

static void TickViperThings(float DeltaTime)
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < ViperThings.size();)
    {
        AActor* Actor = ViperThings[i].Actor.Actor();
        if (!Actor)
        {
            const FViperThing Gone = ViperThings[i];
            ViperThings.erase(ViperThings.begin() + i);
            if (Gone.Kind == 'X')
            {
                AresLog("[Viper] ultime retire apres %.1f s", (Now - Gone.Born) / 1000.f);
                for (auto& Pair : Vipers)
                    Pair.second.FreeUltAt = Now + 800;
            }
            continue;
        }
        const FVector At = Actor->K2_GetActorLocation();
        FViperThing& Thing = ViperThings[i];
        if (Thing.Kind != 'X')
        {
            if (Distance3D(At, Thing.At) > 1.f)
                Thing.MovedAt = Now;
            Thing.At = At;
        }
        if (Thing.Kind == 'G' || Thing.Kind == 'W')
        {
            const bool bOn = Thing.Kind == 'W' ? IsSet(Actor, "WallActivated") : IsRunning(Actor);
            if (bOn != Thing.bOn)
            {
                Thing.bOn = bOn;
                (bOn ? Thing.OnAt : Thing.OffAt) = Now;
                Thing.bSpawned = false;
                AresLog("[Viper] %s %s", Thing.Kind == 'W' ? "mur" : "nuage", bOn ? "allume" : "eteint");
            }
        }
        if (Thing.Kind == 'W')
        {
            ReadWallPoints(Thing.Wall, Actor);
            if (Thing.Wall.Points.size() > 1 && !Thing.bChecked && !LastThing('E') && Now - Thing.Born > 1200)
            {
                Thing.bChecked = true;
                const bool bReady = IsSet(Actor, "WallReady");
                if (!bReady)
                {
                    const uint8 bYes = 1;
                    CallWith(Actor, "SetReadyToDeploy", bYes);
                }
                AresLog("[Viper] mur de %d points, pret par %s", (int)Thing.Wall.Points.size(), bReady ? "le jeu" : "le GS");
            }
        }
        else if (Thing.Kind == 'G')
        {
            const FVector Where = Thing.At;
            bool bCloud = false;
            for (const FViperThing& Other : ViperThings)
                bCloud |= Other.Kind == 'C' && !Other.bEnding && Other.Actor.Actor() && Distance3D(Other.At, Where) < 200.f;
            if (Thing.bOn && !bCloud && !Thing.bSpawned && Now - Thing.OnAt > 500)
            {
                Thing.bSpawned = true;
                if (AActor* Cloud = SpawnForSova("GameObject_Pandemic_4_SmokeZone_C", Where, nullptr))
                    AddViperThing(Cloud, 'C'); // Thing n'est plus valable
            }
            else if (!Thing.bOn && bCloud && Thing.OffAt && Now - Thing.OffAt > 300)
                EndCloud(Where);
        }
        else if (Thing.Kind == 'C')
        {
            if (!Thing.bEnding && IsSet(Actor, "SmokeContracting"))
            {
                Thing.bEnding = true;
                Thing.OffAt = Now;
            }
            if (Thing.bEnding && Now - Thing.OffAt > 2500)
                Actor->K2_DestroyActor();
        }
        else if (Thing.Kind == 'X')
        {
            UObject* Kept = Actor->Instigator;
            AShooterCharacter* Owner = Kept ? Kept->Cast<AShooterCharacter>() : nullptr;
            AShooterPlayerController* PC = PlayerOf(Owner);
            if (!Thing.bChecked && Now - Thing.Born > 7000)
            {
                Thing.bChecked = true;
                Thing.bGame = IsSet(Actor, "PatchActive");
                AresLog("[Viper] ultime conduit par %s", Thing.bGame ? "le jeu" : "le GS");
            }
            if (IsRunning(Actor))
                EndPatch(Thing, "annule par le joueur");
            else if (PC && IsPlayerDead(PC))
                EndPatch(Thing, "mort de Viper");
            else if (Owner && !Thing.bEnding && Now - Thing.Born > 2500)
            {
                const bool bIn = InCells(Thing, Owner->K2_GetActorLocation());
                const float Before = Thing.Outside;
                Thing.Outside = bIn ? max(0.f, Thing.Outside - 3.f * DeltaTime) : Thing.Outside + DeltaTime;
                if (Before <= 0.f && Thing.Outside > 0.f)
                    AresLog("[Viper] hors de l'ultime, 15 s pour revenir");
                if (Thing.Outside >= 15.f)
                    EndPatch(Thing, "15 s dehors");
            }
            if (Thing.bEnding && Now - Thing.OffAt > 3200)
                Actor->K2_DestroyActor();
        }
        ++i;
    }
}

// --- Carburant -------------------------------------------------------------------------------
static void TickFuel(AShooterPlayerController* PC, FViper& Viper, float DeltaTime)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    UActorComponent* Tank = PartOf(Character, "Comp_AbilityFuelSystem_C");
    float* Fuel = Tank ? ValueOf<float>(Tank, "CurrentFuel") : nullptr;
    if (!Fuel)
        return;
    const uint64 Now = GetTickCount64();
    int Running = 0;
    for (const FViperThing& Thing : ViperThings)
        Running += (Thing.Kind == 'G' || Thing.Kind == 'W') && Thing.bOn && Thing.Actor.Actor();
    if (!Viper.bOwnFuel)
    {
        const bool bShould = GetGameState()->Phase == EAresGamePhase::InRound && (Running ? *Fuel > 0.f : *Fuel < 0.999f);
        if (!bShould || fabsf(*Fuel - Viper.Fuel) > 0.0001f)
            Viper.FuelAt = Now;
        Viper.Fuel = *Fuel;
        if (Now - Viper.FuelAt < 2500)
            return;
        Viper.bOwnFuel = true;
        AresLog("[Viper] le carburant ne bougeait pas (%.2f): le GS s'en charge", *Fuel);
    }
    if (GetGameState()->Phase != EAresGamePhase::InRound)
        return;
    const float Before = *Fuel;
    *Fuel = max(0.f, min(1.f, Before + (Running ? -kFuelDrain * Running : kFuelGain) * DeltaTime));
    if (Now >= Viper.FuelTold && *Fuel != Viper.Fuel)
    {
        Viper.FuelTold = Now + 100;
        Viper.Fuel = *Fuel;
        CallSimple(Tank, "OnRep_CurrentFuel");
        Character->ForceNetUpdate();
    }
    if (Before > 0.f && *Fuel <= 0.f)
    {
        CallSimple(Tank, "FuelEmpty"); // les sorts passent d'eux-memes a l'arret
        for (size_t i = 0; i < ViperThings.size(); i++)
            if ((ViperThings[i].Kind == 'G' || ViperThings[i].Kind == 'W') && ViperThings[i].bOn)
                if (AActor* Actor = ViperThings[i].Actor.Actor())
                    if (Actor && IsRunning(Actor))
                        SetRunning(Actor, false, Character);
        AresLog("[Viper] plus de carburant");
    }
}

// --- Touches et etats ------------------------------------------------------------------------
static void TickViperKeys(AShooterPlayerController* PC, FViper& Viper)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    for (int k = 0; k < 2; k++)
    {
        const bool bKey = IsKeyDown(GetInput(Character), kActivationKeys + 4 + k); // Ability1, Ability2
        const bool bPressed = bKey && !Viper.bKeys[k];
        Viper.bKeys[k] = bKey;
        FViperThing* Thing = LastThing(k ? 'W' : 'G');
        AActor* Actor = Thing ? Thing->Actor.Actor() : nullptr;
        const bool bPlaced = Actor && Now - Thing->MovedAt > 250 && (!k || (Thing->Wall.Points.size() > 1 && Thing->bChecked));
        if (bPressed && bPlaced && !Viper.CheckAt[k] && !IsPlayerDead(PC) && GetGameState()->Phase == EAresGamePhase::InRound)
        {
            Viper.bBefore[k] = IsRunning(Actor);
            Viper.CheckAt[k] = Now + 700;
            Viper.ScanUntil = max(Viper.ScanUntil, Now + 4000);
        }
        if (!Viper.CheckAt[k] || Now < Viper.CheckAt[k])
            continue;
        Viper.CheckAt[k] = 0;
        AAresEquippable* Item = FindAbility(Character, k ? "Ability_Pandemic_E" : "Ability_Pandemic_4");
        const std::string State = Item ? ViperStates[Item] : "";
        const bool bAfter = Actor && IsRunning(Actor);
        UActorComponent* Tank = PartOf(Character, "Comp_AbilityFuelSystem_C");
        const float* Fuel = Tank ? ValueOf<float>(Tank, "CurrentFuel") : nullptr;
        AresLog("[Viper] touche %s: %d -> %d, etat=%s, carburant=%.2f", k ? "mur" : "nuage", (int)Viper.bBefore[k], (int)bAfter, State.c_str(), Fuel ? *Fuel : -1.f);
        if (!Actor || bAfter != Viper.bBefore[k])
            continue;
        const bool bWaits = State.empty() || State == "InactiveState" || State == "RespondToEventState_TurnOn" || State == "UnequipState";
        if (!bAfter && bWaits && Fuel && *Fuel >= kFuelNeeded)
            SetRunning(Actor, true, Character);
        else if (bAfter && Now - Thing->OnAt > 2600)
            SetRunning(Actor, false, Character);
    }
}

static void PressViperUse(AShooterPlayerController* PC, FViper& Viper) // reprendre la grenade
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    FViperThing* Thing = LastThing('G');
    AActor* Actor = Thing ? Thing->Actor.Actor() : nullptr;
    UResourceComponent* Charges = ChargesOf(FindAbility(Body, "Ability_Pandemic_4"));
    if (Thing && Thing->UsedAt && Now - Thing->UsedAt > 350)
    {
        const FVector At = Thing->At;
        const int Before = Thing->Charges;
        EndCloud(At);
        if (Actor)
            Actor->K2_DestroyActor();
        const bool bGame = Charges && Charges->AuthResourceAmount > Before;
        if (Charges && !bGame)
            SetCharges(Charges, Before + 1);
        AresLog("[Viper] grenade reprise, charge rendue par %s", bGame ? "le jeu" : "le GS");
        return;
    }
    auto It = UsePressedAt.find(PC);
    if (It == UsePressedAt.end() || Viper.UseSeen == It->second)
        return;
    Viper.UseSeen = It->second;
    const EAresGamePhase Phase = GetGameState()->Phase;
    if (!Actor || Thing->UsedAt || IsPlayerDead(PC) || Plant.Start || Now - Thing->MovedAt < 400 || (Phase != EAresGamePhase::RoundStarting && Phase != EAresGamePhase::InRound))
        return;
    const FVector Eye = EyeOf(Body), Way = LookOf(PC->GetControlRotation());
    const float Distance = max(1.f, Distance3D(Eye, Thing->At));
    const float Aim = ((Thing->At.X - Eye.X) * Way.X + (Thing->At.Y - Eye.Y) * Way.Y + (Thing->At.Z - Eye.Z) * Way.Z) / Distance;
    if (Distance > 290.f || Aim < 0.8f)
        return;
    Thing->UsedAt = Now;
    Thing->Charges = Charges ? Charges->AuthResourceAmount : 0;
    Viper.ScanUntil = max(Viper.ScanUntil, Now + 3000);
    UActorComponent* Component = Actor->GetComponentByClass(UUsableComponent::StaticClass());
    UUsableComponent* Usable = Component ? Component->Cast<UUsableComponent>() : nullptr;
    UInteractableUserComponent* User = GetUser(Body);
    if (Usable && User)
        Broadcast(&Usable->OnUseSuccessful, &User);
}

static void SpendViperUltimate(AShooterPlayerController* PC, FViper& Viper, const char* Why)
{
    if (Viper.bSpent)
        return;
    Viper.bSpent = true;
    UResourceComponent* Charge = GetUltimate(PC);
    AShooterPlayerState* State = GetShooterState(PC);
    if (AbilitiesAreFree() || !Charge || !State)
        return;
    SetCharges(Charge, 0);
    State->NumUltimatePoints = 0;
    State->ForceNetUpdate();
    UltimateUsed[PC] = false; // les points gagnes ensuite dans la manche comptent
    AresLog("[Viper] ultime depensee (%s)", Why);
}

static void HandleViperEvent(AShooterPlayerController* PC, FViper& Viper, const std::string& Name, const FSovaEvent& Event)
{
    if (Event.State != "InactiveState")
        Viper.ScanUntil = max(Viper.ScanUntil, Event.At + 12000);
    if (Name.find("Ability_Pandemic_E") == 0 && Event.State == "SpawnActor_SmokeScreenManager")
    {
        Viper.WallFrom = Event.At;
        Viper.WallAt = Event.At + 250;
    }
    if (Name.find("Ability_Pandemic_X") == 0)
    {
        if (Event.State == "SpawnForwardPatch")
        {
            Viper.UltFrom = Event.At;
            Viper.UltAt = Event.At + 350;
            Viper.bSpent = false;
        }
        else if (Event.State == "ConsumeResourcesState")
            SpendViperUltimate(PC, Viper, "le jeu");
    }
}

static void TickViperFallbacks(AShooterPlayerController* PC, FViper& Viper)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (Viper.WallAt && Now >= Viper.WallAt)
    {
        Viper.WallAt = 0;
        FViperThing* Wall = LastThing('W');
        const bool bGame = Wall && Wall->Born + 200 >= Viper.WallFrom;
        FViperThing* Shot = LastThing('E');
        if (!bGame && Shot)
        {
            const FKept Flying = Shot->Actor;
            if (AActor* Manager = SpawnForSova("GameObject_Pandemic_E_SmokeScreenManager_C", Shot->At, nullptr))
            {
                AddViperThing(Manager, 'W');
                UObject* Given = Manager;
                CallWith(PartOf(Flying.Actor(), "Comp_Pandemic_SmokeScreen_ManagerTracker_C"), "SetupSmokeScreenManager", Given);
            }
        }
        AresLog("[Viper] mur cree par %s (projectile %s)", bGame ? "le jeu" : "le GS", Shot ? "en vol" : "absent");
    }
    if (Viper.UltAt && Now >= Viper.UltAt)
    {
        Viper.UltAt = 0;
        FViperThing* Patch = LastThing('X');
        const bool bGame = Patch && Patch->Born + 200 >= Viper.UltFrom;
        if (!bGame && !IsPlayerDead(PC))
        {
            FVector At = Character->K2_GetActorLocation(), Floor;
            if (FindFloor(FVector(At.X, At.Y, At.Z - 50.f), Character, nullptr, Floor))
                At = FVector(Floor.X, Floor.Y, Floor.Z + 5.f);
            if (AActor* Actor = SpawnForSova("Patch_Pandemic_X_Circular_C", At, nullptr))
            {
                CallWith(Actor, "AuthSetPatchCenter", At);
                AddViperThing(Actor, 'X');
            }
        }
        AresLog("[Viper] ultime pose par %s", bGame ? "le jeu" : "le GS");
    }
    if (Viper.FreeUltAt && Now >= Viper.FreeUltAt) // nuage parti : le sort doit se liberer
    {
        Viper.FreeUltAt = 0;
        SpendViperUltimate(PC, Viper, "le GS");
        AAresEquippable* Item = FindAbility(Character, "Ability_Pandemic_X");
        const std::string State = Item ? ViperStates[Item] : "";
        if (State == "WaitForDisarm")
        {
            struct { UObject* To; float Delay; } Go{ ReadIf(Item, "TimedState_PostConsumeResource"), 0.f };
            if (Go.To)
                CallWith(ReadIf(Item, "WaitForDisarm"), "GoToState", Go);
        }
        AresLog("[Viper] etat de l'ultime a la fin: %s", State.c_str());
    }
    const bool bDead = IsPlayerDead(PC);
    if (bDead && !Viper.bWasDead) // tout s'eteint avec elle
        for (size_t i = 0; i < ViperThings.size(); i++)
            if ((ViperThings[i].Kind == 'G' || ViperThings[i].Kind == 'W') && ViperThings[i].bOn)
                if (AActor* Actor = ViperThings[i].Actor.Actor())
                    SetRunning(Actor, false, Character);
    Viper.bWasDead = bDead;
}

static void TickViper()
{
    static double Last = 0.0;
    const double Clock = ScanClock();
    const float DeltaTime = (float)min(0.1, (Clock - Last) / 1000.0);
    Last = Clock;
    const std::vector<FSovaEvent> Events = std::move(ViperEvents);
    ViperEvents.clear();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    for (const FSovaEvent& Event : Events)
    {
        UObject* Found = Event.Item.Get();
        AAresEquippable* Item = Found ? Found->Cast<AAresEquippable>() : nullptr;
        for (AShooterPlayerController* PC : Players)
            if (Item && OwnsItem(PC->CachedShooterCharacter, Item))
                HandleViperEvent(PC, Vipers[PC], Item->GetName(), Event);
    }
    for (auto It = Vipers.begin(); It != Vipers.end();) // joueur parti : pointeur perime
        It = std::find(Players.begin(), Players.end(), It->first) == Players.end() ? Vipers.erase(It) : std::next(It);
    bool bScan = false;
    for (AShooterPlayerController* PC : Players)
        if (IsViper(PC->CachedShooterCharacter))
            bScan |= GetTickCount64() < Vipers[PC].ScanUntil;
    if (bScan)
        FindViperThings();
    for (AShooterPlayerController* PC : Players)
    {
        if (!IsViper(PC->CachedShooterCharacter))
            continue;
        FViper& Viper = Vipers[PC];
        if (Viper.RestAt && GetTickCount64() >= Viper.RestAt)
        {
            Viper.RestAt = 0;
            if (GetGameState()->Phase == EAresGamePhase::RoundStarting && ViperThings.empty())
                for (const char* Part : { "Ability_Pandemic_4", "Ability_Pandemic_E" })
                {
                    AAresEquippable* Item = FindAbility(PC->CachedShooterCharacter, Part);
                    if (Item && ViperStates[Item] == "RespondToEventState_TurnOn") // la premiere remise n'a pas pris
                    {
                        RestViper(PC->CachedShooterCharacter, "serveur, second essai");
                        break;
                    }
                }
        }
        TickViperKeys(PC, Viper);
        PressViperUse(PC, Viper);
        TickViperFallbacks(PC, Viper);
        TickFuel(PC, Viper, DeltaTime);
    }
    if (!ViperThings.empty())
        TickViperThings(DeltaTime);
    TickPoison();
}

static void ResetViper(bool bNewRound) // debut de manche, ou erreur
{
    const std::vector<FViperThing> Old = std::move(ViperThings);
    ViperThings.clear();
    ViperEvents.clear();
    Poisoned.clear();
    Vipers.clear();
    if (!bNewRound)
        return;
    ViperStates.clear();
    for (const FViperThing& Thing : Old)
        if (AActor* Actor = Thing.Actor.Actor())
            Actor->K2_DestroyActor();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (IsViper(PC->CachedShooterCharacter))
        {
            RestViper(PC->CachedShooterCharacter, "serveur");
            Vipers[PC].RestAt = GetTickCount64() + 800;
        }
        UActorComponent* Tank = IsViper(PC->CachedShooterCharacter) ? PartOf(PC->CachedShooterCharacter, "Comp_AbilityFuelSystem_C") : nullptr;
        float* Fuel = Tank ? ValueOf<float>(Tank, "CurrentFuel") : nullptr;
        const float* Start = Tank ? ValueOf<float>(Tank, "StartingFuel") : nullptr;
        if (!Fuel || !Start)
            continue;
        *Fuel = *Start;
        CallSimple(Tank, "OnRep_CurrentFuel");
        PC->CachedShooterCharacter->ForceNetUpdate();
    }
}

// --- Client : dessin de l'ultime --------------------------------------------------------------
// Le vrai serveur envoie la forme du nuage (une grille de cases) et le jeu en fait un volume. Le
// GS ne l'envoie pas : le client la calcule et la donne a la fonction du jeu qui la recoit. Si le
// jeu ne construit rien, on remplit la zone avec le dome du petit nuage.
struct FViperDraw
{
    FKept Patch;
    uint64 Seen = 0, EndAt = 0, ExpandAt = 0;
    bool bChecked = false, bGrid = false, bForced = false;
    std::vector<FViperCell> Domes, Cells;
    std::vector<FKept> Emitters;
};
static std::vector<FViperDraw> ViperDraws;

static UObject* DomeEffect()
{
    static FKept Known;
    static uint64 Again = 0;
    if (UObject* Found = Known.Get())
        return Found;
    if (GetTickCount64() < Again)
        return nullptr;
    Again = GetTickCount64() + 1000;
    for (UParticleSystem* System : GetObjectsOfClass<UParticleSystem>())
        if (System->GetName() == "Pandemic_4_SmokeDome")
        {
            Known = FKept(System);
            return System;
        }
    return nullptr;
}

// Un noeud tous les 2 m, dans l'axe choisi par le jeu ; une case se remplit quand ses quatre coins
// sont dedans. Il faut une marge vide autour.
static bool GiveCloudGrid(ACellularPatch* Patch, const std::vector<FViperCell>& Cells)
{
    void** Table = *(void***)Patch;
    if (__int64(Table[0x650 / 8]) != __int64(ImageBase) + 0x1940F30)
    {
        AresLog("[Viper] grille: fonction du jeu introuvable");
        return false;
    }
    const FVector Root = Patch->K2_GetActorLocation(), F = Patch->ForwardVector, R = Patch->RightVector;
    const float Size = Patch->CellSize;
    if (Cells.empty() || Size < 50.f || F.X * F.X + F.Y * F.Y < 0.5f || R.X * R.X + R.Y * R.Y < 0.5f)
    {
        AresLog("[Viper] grille impossible: %d cases, taille %.0f, axe (%.2f %.2f)", (int)Cells.size(), Size, F.X, F.Y);
        return false;
    }
    std::vector<float> Tops;
    for (const FViperCell& Cell : Cells) // le nuage s'arrete au plafond
    {
        float Top = 160.f;
        for (const float High : { 350.f, 290.f, 230.f })
            if (IsClear(FVector(Cell.At.X, Cell.At.Y, Cell.At.Z + 60.f), FVector(Cell.At.X, Cell.At.Y, Cell.At.Z + High), Patch, nullptr))
            {
                Top = High;
                break;
            }
        Tops.push_back(Top);
    }
    static const int Half = 34, Side = 2 * Half + 1;
    std::vector<int> Which(Side * Side, -1);
    std::vector<float> Far(Side * Side, 1e6f);
    auto At = [](int X, int Y) { return (Y + Half) * Side + X + Half; };
    int Start = -1, StartFar = 1000;
    for (int Y = -Half + 1; Y < Half; Y++)
        for (int X = -Half + 1; X < Half; X++)
        {
            const float PX = Root.X + Size * (F.X * X + R.X * Y), PY = Root.Y + Size * (F.Y * X + R.Y * Y);
            float Best = Size * 0.5f + 1.f;
            for (size_t i = 0; i < Cells.size(); i++)
            {
                const float Off = max(fabsf(PX - Cells[i].At.X), fabsf(PY - Cells[i].At.Y));
                if (Off < Best)
                {
                    Best = Off;
                    Which[At(X, Y)] = (int)i;
                }
            }
            if (Which[At(X, Y)] >= 0 && abs(X) + abs(Y) < StartFar)
            {
                StartFar = abs(X) + abs(Y);
                Start = At(X, Y);
            }
        }
    if (Start < 0)
        return false;
    Far[Start] = 0.f;
    for (bool bMore = true; bMore;) // distance au centre, en cases, sans traverser les murs
    {
        bMore = false;
        for (int Y = -Half + 1; Y < Half; Y++)
            for (int X = -Half + 1; X < Half; X++)
                if (Which[At(X, Y)] >= 0)
                    for (int DY = -1; DY <= 1; DY++)
                        for (int DX = -1; DX <= 1; DX++)
                        {
                            const float Next = Far[At(X + DX, Y + DY)] + (DX && DY ? 1.4142f : 1.f);
                            if (Next < Far[At(X, Y)] - 0.001f && Far[At(X + DX, Y + DY)] < 1e5f)
                            {
                                Far[At(X, Y)] = Next;
                                bMore = true;
                            }
                        }
    }
    int MinX = Half, MinY = Half, MaxX = -Half, MaxY = -Half, Inside = 0, Edges = 0, Blocks = 0;
    float Low = 1e9f, High = -1e9f, Longest = 2.f;
    auto IsIn = [&](int X, int Y) { return Far[At(X, Y)] < 1e5f; };
    for (int Y = -Half + 1; Y < Half; Y++)
        for (int X = -Half + 1; X < Half; X++)
            if (IsIn(X, Y))
            {
                const int i = Which[At(X, Y)];
                MinX = min(MinX, X); MinY = min(MinY, Y);
                MaxX = max(MaxX, X); MaxY = max(MaxY, Y);
                Low = min(Low, Cells[i].At.Z);
                High = max(High, Cells[i].At.Z + Tops[i]);
                Longest = max(Longest, Far[At(X, Y)]);
                Blocks += IsIn(X + 1, Y) && IsIn(X, Y + 1) && IsIn(X + 1, Y + 1);
                ++Inside;
            }
    if (Blocks < 4)
    {
        AresLog("[Viper] grille trop petite: %d noeuds, %d carres", Inside, Blocks);
        return false;
    }
    --MinX; --MinY; ++MaxX; ++MaxY;
    const int Line = MaxX - MinX + 1, Rows = MaxY - MinY + 1;
    std::vector<FPatchNode> Nodes(Line * Rows);
    memset((void*)Nodes.data(), 0, Nodes.size() * sizeof(FPatchNode));
    for (int Y = MinY; Y <= MaxY; Y++)
        for (int X = MinX; X <= MaxX; X++)
        {
            FPatchNode& Node = Nodes[(Y - MinY) * Line + X - MinX];
            const bool bIn = IsIn(X, Y);
            float Floor = 0.f, Top = 0.f, OutX = 0.f, OutY = 0.f;
            int Near = 0;
            bool bEdge = false;
            for (int DY = -1; DY <= 1; DY++)
                for (int DX = -1; DX <= 1; DX++)
                {
                    const int NX = X + DX, NY = Y + DY;
                    if (abs(NX) >= Half || abs(NY) >= Half)
                        continue;
                    if (IsIn(NX, NY))
                    {
                        const int i = Which[At(NX, NY)];
                        Floor += Cells[i].At.Z;
                        Top += Cells[i].At.Z + Tops[i];
                        ++Near;
                    }
                    else
                    {
                        bEdge = true;
                        OutX += F.X * DX + R.X * DY;
                        OutY += F.Y * DX + R.Y * DY;
                    }
                }
            const int i = bIn ? Which[At(X, Y)] : -1;
            Node.FloorZ = bIn ? Cells[i].At.Z : Near ? Floor / Near : Low;
            Node.CeilingZ = bIn ? Cells[i].At.Z + Tops[i] : Near ? Top / Near : High;
            Node.Distance = bIn ? Far[At(X, Y)] : 3.4e38f;
            const float Length = sqrtf(OutX * OutX + OutY * OutY);
            Node.Normal.X = bIn && bEdge && Length > 0.01f ? OutX / Length : 0.f;
            Node.Normal.Y = bIn && bEdge && Length > 0.01f ? OutY / Length : 0.f;
            Node.Normal.Z = Node.Normal.X == 0.f && Node.Normal.Y == 0.f ? 1.f : 0.f;
            Node.bEdgePoint = bIn && bEdge;
            Node.Status = bIn ? ENodeStatus::Inside : ENodeStatus::Outside;
            Node.ListIndex = -1;
            Edges += bIn && bEdge;
        }
    alignas(16) uint8 Raw[sizeof(FNodeGrid)] = {}; // le jeu recopie le tableau, il ne le garde pas
    FNodeGrid* Grid = (FNodeGrid*)Raw;
    Grid->Min.X = MinX; Grid->Min.Y = MinY;
    Grid->Max.X = MaxX; Grid->Max.Y = MaxY;
    Grid->LowestNode = Low;
    Grid->HeighestNode = High;
    Grid->MaxDistance = Longest;
    *(void**)(Raw + 0x20) = Nodes.data();
    *(int32*)(Raw + 0x28) = *(int32*)(Raw + 0x2C) = (int32)Nodes.size();
    Grid->bPatchIsValid = true;
    Grid->LineSize = Line;
    ((void (*)(ACellularPatch*, const FNodeGrid*))Table[0x650 / 8])(Patch, Grid);
    AresLog("[Viper] grille donnee au jeu: %dx%d, %d noeuds dont %d au bord, %d carres, hauteur %.0f a %.0f, etendue %.1f, construite=%d", Line, Rows, Inside, Edges, Blocks, Low, High, Longest, (int)Patch->PatchBuilt());
    return Patch->PatchBuilt();
}

static UCloudMesh* CloudOf(AActor* Patch)
{
    return Patch ? (UCloudMesh*)Patch->GetComponentByClass(UCloudMesh::StaticClass()) : nullptr;
}

// Le jeu essaie d'ouvrir le nuage une seule fois ; s'il etait trop tot, on le lui redemande.
static void OpenCloud(FViperDraw& Draw, ACellularPatch* Patch)
{
    const uint64 Now = GetTickCount64();
    UCloudMesh* Mesh = CloudOf(Patch);
    if (!Draw.bGrid || !Mesh || IsSet(Patch, "PatchActive"))
        return;
    const bool bBuilt = Mesh->MeshBuilt();
    if (!bBuilt && !Draw.bForced && Now - Draw.Seen > 500)
    {
        Draw.bForced = true;
        Mesh->bForceFinish = true;
        AresLog("[Viper] volume pas fini en 0,5 s : termine d'un coup");
    }
    const float* StartAt = ValueOf<float>(Patch, "ServerPatchStartTime");
    if (bBuilt && Now >= Draw.ExpandAt && StartAt && UWorld::GetWorld()->GameState->GetServerWorldTimeSeconds() > *StartAt + 0.15f)
    {
        Draw.ExpandAt = Now + 600;
        CallSimple(Patch, "Expand");
        AresLog("[Viper] ouverture demandee: actif=%d", (int)IsSet(Patch, "PatchActive"));
    }
}

// Dans le nuage, le jeu met un voile vert plein ecran tant que le personnage n'a pas l'effet de vue
// courte, que le vrai serveur envoie. Le client se le donne donc lui-meme, et l'ote en sortant.
struct FViperSight
{
    FKept Character;
    FEffectID ID{};
    uint64 Since = 0;
    bool bOn = false, bTold = false;
};
static FViperSight ViperSight;

static void EndSight(const char* Why)
{
    if (!ViperSight.bOn)
        return;
    if (AActor* Old = ViperSight.Character.Actor())
        UEffectsBlueprintLibrary::StopContinuousEffect(Old, Old, ViperSight.ID, EStopEffectType::Normal);
    AresLog("[Viper] vue courte otee (%s)", Why);
    ViperSight = FViperSight();
}

static void WatchSight(APlayerController* Local)
{
    static uint64 Next = 0;
    const uint64 Now = GetTickCount64();
    if (Now < Next)
        return;
    Next = Now + 50;
    AShooterCharacter* Character = Local && Local->Pawn ? Local->Pawn->Cast<AShooterCharacter>() : nullptr;
    if (ViperSight.bOn && ViperSight.Character.Get() != Character)
        EndSight("autre personnage");
    if (!Character || !Character->DamageHandler)
        return;
    UDamageSectionComponent* Health = GetSection(Character, EDamageSectionType::Health);
    if (Health && Health->Life <= 1.f) // mort : voir Hurt
        return EndSight("mort");

    AActor* Around = nullptr;
    float Depth = 0.f;
    for (const FViperDraw& Draw : ViperDraws)
    {
        AActor* Patch = Draw.Patch.Actor();
        UFunction* Function = Patch && IsSet(Patch, "PatchActive") ? Patch->Class->FindFunction("CharacterDistanceToSmokeSurface") : nullptr;
        if (!Function)
            continue;
        struct { AShooterCharacter* Character; float Distance, Edge; uint8 Rest[0x100]; } Parms{ Character };
        Patch->ProcessEvent(Function, &Parms);
        const float* Reach = ValueOf<float>(Patch, "DistanceFromSmokeToApplyBuff");
        if (Parms.Distance <= (Reach ? *Reach : 20.f)) // negatif a l'interieur
        {
            Around = Patch;
            Depth = Parms.Distance;
        }
    }
    if (!Around)
        return EndSight("sortie du nuage");
    if (!ViperSight.bOn)
    {
        UClass* Effect = ClassNamed("FXC_Pandemic_Nearsight_Ult_Vision_C");
        if (!Effect)
            return;
        const FEffectData Data{};
        TSubclassOf<AEffectContainer> Class = Effect;
        ViperSight.ID = UEffectsBlueprintLibrary::PlayContinuousEffect(Class, Character, Around, Data, Character, FVector(0.f, 0.f, 0.f), FRotator(0.f, 0.f, 0.f), FName(), true, EAresAlliance::Alliance_Any);
        ViperSight.Character = FKept(Character);
        ViperSight.Since = Now;
        ViperSight.bOn = true;
        AresLog("[Viper] vue courte donnee, profondeur %.0f, effet %lld", Depth, (long long)ViperSight.ID.EffectID);
        return;
    }
    if (ViperSight.bTold || Now - ViperSight.Since < 700 || Depth > -120.f)
        return;
    ViperSight.bTold = true; // le voile a-t-il baisse ?
    TArray<AActor*> Attached;
    Character->GetAttachedActors(&Attached);
    bool bWorn = false;
    AActor* Veil = nullptr;
    for (AActor* Actor : Attached)
    {
        const std::string Name = Actor ? Actor->Class->GetName() : "";
        bWorn |= Name == "FXC_Pandemic_Nearsight_Ult_Vision_C";
        if (Name == "FXC_Pandemic_X_OverlappingPatch_C")
            Veil = Actor;
    }
    struct { float Alpha, Distance; uint8 Rest[0x100]; } Parms{ -1.f };
    UFunction* Function = Veil ? Veil->Class->FindFunction("GetSmokeAlpha") : nullptr;
    if (Function)
        Veil->ProcessEvent(Function, &Parms);
    float* Most = ValueOf<float>(Veil, "MaxSmokeAlpha");
    AresLog("[Viper] dans le nuage: effet porte=%d, voile=%.2f sur %.2f, profondeur %.0f", (int)bWorn, Parms.Alpha, Most ? *Most : -1.f, Depth);
    if (Most && Parms.Alpha > 0.9f) // le jeu le laisse plein : on le rend leger
    {
        *Most = 0.25f;
        AresLog("[Viper] voile allege par le GS");
    }
}

static void ClientViperUnsafe()
{
    static uint64 NextScan = 0;
    const uint64 Now = GetTickCount64();
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return;
    if (Now >= NextScan)
    {
        NextScan = Now + 100;
        for (ACellularPatch* Patch : GetObjectsOfClass<ACellularPatch>())
        {
            if (Patch->bActorIsBeingDestroyed || Patch->Class->GetName().find("Patch_Pandemic_X_") != 0 || Patch->GetName().find("Default__") == 0)
                continue;
            bool bKnown = false;
            for (const FViperDraw& Draw : ViperDraws)
                bKnown |= Draw.Patch.Object == Patch && Draw.Patch.Index == Patch->Index;
            if (bKnown)
                continue;
            FViperDraw Fresh;
            Fresh.Patch = FKept(Patch);
            Fresh.Seen = Now;
            const FVector* Center = ValueOf<FVector>(Patch, "PatchCenter");
            Fresh.Cells = SpreadCells(Center && (Center->X != 0.f || Center->Y != 0.f) ? *Center : Patch->K2_GetActorLocation(), Patch);
            Fresh.bGrid = GiveCloudGrid(Patch, Fresh.Cells);
            ViperDraws.push_back(Fresh);
        }
    }
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    WatchSight(Local);
    static uint64 NextRest = 0;
    AShooterPlayerController* Me = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    if (Now >= NextRest)
    {
        NextRest = Now + 400;
        if (Me && IsViper(Me->CachedShooterCharacter) && ((AShooterGameState*)World->GameState)->Phase == EAresGamePhase::RoundStarting)
            for (const char* Part : { "Ability_Pandemic_4", "Ability_Pandemic_E" })
            {
                static std::unordered_map<UObject*, int> Late;
                AAresEquippable* Item = FindAbility(Me->CachedShooterCharacter, Part);
                UEquippableStateMachineComponent* Machine = Item ? Item->EquippableStateMachine : nullptr;
                UObject* Mine = Machine ? *(UObject**)(__int64(Machine) + 0x1A8) : nullptr; // etat predit
                UObject* Real = Machine ? *(UObject**)(__int64(Machine) + 0x1B0) : nullptr; // etat du serveur
                const bool bLate = Mine && Real && Mine != Real && Real->GetName() == "InactiveState" && (Mine->GetName() == "RespondToEventState_TurnOn" || Mine->GetName() == "DeactivateCooldown");
                Late[Item] = bLate ? Late[Item] + 1 : 0;
                if (Late[Item] >= 2)
                {
                    Late[Item] = 0;
                    RestViper(Me->CachedShooterCharacter, "client");
                    break;
                }
            }
    }
    for (size_t i = 0; i < ViperDraws.size();)
    {
        FViperDraw& Draw = ViperDraws[i];
        AActor* Patch = Draw.Patch.Actor();
        if (Patch && !Draw.EndAt)
            OpenCloud(Draw, (ACellularPatch*)Patch);
        if (Patch && !Draw.bChecked && Now - Draw.Seen > (Draw.bGrid ? 2600u : 1300u))
        {
            Draw.bChecked = true;
            const bool bGame = IsSet(Patch, "PatchActive");
            if (!bGame)
                for (const FViperCell& Cell : Draw.Cells) // un dome couvre plusieurs cases
                {
                    bool bCovered = false;
                    for (const FViperCell& Dome : Draw.Domes)
                        bCovered |= Distance3D(Dome.At, Cell.At) < 340.f;
                    if (!bCovered)
                        Draw.Domes.push_back(Cell);
                }
            if (UCloudMesh* Mesh = CloudOf(Patch))
                AresLog("[Viper] volume du jeu: fini=%d, cache=%d, visible=%d, matiere=%s", (int)Mesh->MeshBuilt(), (int)Mesh->bHiddenInGame, (int)Mesh->IsVisible(), NameOf(Mesh->GetMaterial(0)).c_str());
            AresLog("[Viper] nuage de l'ultime dessine par %s: %d domes, effet=%s", bGame ? "le jeu" : "le GS", (int)Draw.Domes.size(), NameOf(DomeEffect()).c_str());
        }
        const float* Collapse = Patch ? ValueOf<float>(Patch, "PatchEndTimestamp") : nullptr;
        AGameStateBase* GameState = World->GameState;
        const bool bCollapse = Collapse && *Collapse > 0.f && *Collapse < GameState->GetServerWorldTimeSeconds() + 60.f; // 6000 s plus tard tant qu'il tient
        if (!Draw.EndAt && (!Patch || (Draw.bChecked && bCollapse)))
        {
            Draw.EndAt = Now;
            for (const FKept& Kept : Draw.Emitters)
                if (UObject* Emitter = Kept.Get())
                    ((UParticleSystemComponent*)Emitter)->Deactivate();
        }
        if (Draw.EndAt && Now - Draw.EndAt > 2500 && !Patch)
        {
            for (const FKept& Kept : Draw.Emitters)
                if (UObject* Emitter = Kept.Get())
                    ((UParticleSystemComponent*)Emitter)->K2_DestroyComponent(Emitter);
            ViperDraws.erase(ViperDraws.begin() + i);
            continue;
        }
        if (!Draw.EndAt && !Draw.Domes.empty())
        {
            const float Reach = (Now - Draw.Seen - 1300) / 5000.f * max(1.f, Draw.Domes.back().Reach);
            if (Draw.Domes.front().Reach <= Reach)
            {
                const FVector Floor = Draw.Domes.front().At;
                UObject* Template = DomeEffect();
                if (Template)
                {
                    const float Last = Draw.Domes.back().Reach;
                    Draw.Domes.erase(Draw.Domes.begin());
                    if (!Draw.Domes.empty())
                        Draw.Domes.back().Reach = Last;
                    UParticleSystemComponent* Emitter = UGameplayStatics::SpawnEmitterAtLocation(World, (UParticleSystem*)Template, FVector(Floor.X, Floor.Y, Floor.Z + 120.f), FRotator(0.f, 0.f, 0.f), FVector(1.f, 1.f, 1.f), false, EPSCPoolMethod::None, false, 0.f);
                    if (Emitter)
                        Draw.Emitters.push_back(FKept(Emitter));
                }
            }
        }
        if (Local && Local->PlayerCameraManager && !Draw.Emitters.empty()) // le dome du jeu regarde toujours le joueur
        {
            const FVector Eye = Local->PlayerCameraManager->GetCameraLocation();
            for (const FKept& Kept : Draw.Emitters)
                if (UObject* Object = Kept.Get())
                {
                    UParticleSystemComponent* Emitter = (UParticleSystemComponent*)Object;
                    Emitter->SetHiddenInGame(Distance3D(Emitter->K2_GetComponentLocation(), Eye) < 450.f, true);
                    Emitter->K2_SetWorldRotation(UKismetMathLibrary::FindLookAtRotation(Emitter->K2_GetComponentLocation(), Eye), false, nullptr, false);
                }
        }
        ++i;
    }
}

static void ClientViper() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientViperUnsafe))
    {
        bBroken = true;
        AresLog("[Viper] ERREUR : dessin de l'ultime coupe");
    }
}
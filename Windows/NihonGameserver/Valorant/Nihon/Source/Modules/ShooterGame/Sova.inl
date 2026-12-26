// Sova (Hunter), inclus par Abilities.inl, apres Omen.inl.
//
// Le jeu pose lui-meme fleches et ultime. Le GS complete ce que l'exe ne fait plus : degats,
// silhouettes des ennemis reperes, recharge, et prise en main du drone.

struct FSovaEvent // etat traverse par un sort, parfois plusieurs dans la meme image
{
    FKept Item;
    std::string State;
    uint64 At;
};
static std::vector<FSovaEvent> SovaEvents;

struct FSovaObject
{
    FKept Actor;
    char Kind = 0; // P fleche, E explosion, S balise, N onde, D flechette
    bool bShock = false, bBeacon = false, bDone = false;
    FVector Last;
    uint64 Born = 0, MovedAt = 0;
    int Step = 0;
    std::vector<int> Seen; // bots deja traites par cette onde
};
static std::vector<FSovaObject> SovaObjects;

struct FSova
{
    uint64 ScanUntil = 0, RechargeAt = 0, LaserAt = 0, SpentAt = 0;
    int Charges = -1;
    uint64 DeployAt = 0;                      // le drone doit etre pris en main
    FKept Drone;
    uint64 PilotAt = 0, ReturnAt = 0, DartAt = 0;
    FKept Dart; // etat qui vise
};
static std::unordered_map<AShooterPlayerController*, FSova> Sovas;

struct FReveal { FKept Pawn; FEffectID ID; uint64 Until; };
static std::vector<FReveal> Reveals;

static void OnCypherState(UObject* Ability, UObject* State); // Cypher.inl
static void OnReynaState(UObject* Ability, UObject* State);  // Reyna.inl
static void OnSageState(UObject* Ability, UObject* State);   // Thorne.inl
static void OnRazeState(UObject* Ability, UObject* State);   // Clay.inl
static void OnViperState(UObject* Ability, UObject* State);  // Viper.inl
static void OnKilljoyState(UObject* Ability, UObject* State); // Killjoy.inl
static void OnSargeState(UObject* Ability, UObject* State); // Sarge.inl
static void OnBreachState(UObject* Ability, UObject* State); // Breach.inl
void OnSovaState(UObject* Ability, UObject* State) // AresInventory.cpp
{
    if (Ability && State && Ability->GetName().find("Ability_Gumshoe_") == 0)
        OnCypherState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Vampire_") == 0)
        OnReynaState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Thorne_") == 0)
        OnSageState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Clay_") == 0)
        OnRazeState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Pandemic_") == 0)
        OnViperState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Killjoy_") == 0)
        OnKilljoyState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Sarge_") == 0)
        OnSargeState(Ability, State);
    if (Ability && State && Ability->GetName().find("Ability_Breach_") == 0)
        OnBreachState(Ability, State);
    if (!Ability || !State || Ability->GetName().find("Ability_Hunter_") != 0)
        return;
    const std::string Name = State->GetName();
    const uint64 Now = GetTickCount64();
    if (!SovaEvents.empty() && SovaEvents.back().Item.Object == Ability && SovaEvents.back().State == Name && Now - SovaEvents.back().At < 60)
        return;
    if (SovaEvents.size() < 100)
        SovaEvents.push_back({ FKept(Ability), Name, Now });
}

static UClass* ClassNamed(const char* Name)
{
    static std::unordered_map<std::string, UClass*> Known;
    static std::unordered_map<std::string, uint64> Again;
    UClass*& Found = Known[Name];
    if (!Found && GetTickCount64() < Again[Name]) // pas chargee : ne pas tout parcourir a chaque appel
        return nullptr;
    Again[Name] = GetTickCount64() + 3000;
    if (!Found)
        for (UClass* Class : GetObjectsOfClass<UClass>())
            if (Class->GetName() == Name)
                Found = Class;
    if (!Found)
        AresLog("[Sova] classe pas chargee: %s", Name);
    return Found;
}

static FVector LookOf(const FRotator& View)
{
    const float Yaw = View.Yaw * 0.01745329f, Pitch = View.Pitch * 0.01745329f;
    return FVector(cosf(Yaw) * cosf(Pitch), sinf(Yaw) * cosf(Pitch), sinf(Pitch));
}

static AShooterPlayerController* PlayerOf(UObject* Character)
{
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC->CachedShooterCharacter == Character)
            return PC;
    return nullptr;
}

// Silhouette a travers les murs. Seconds = 0 : effet bref qui s'arrete seul.
static void Reveal(FBot& Bot, const char* EffectName, float Seconds, const char* Why)
{
    UClass* Effect = ClassNamed(EffectName);
    if (!Effect || !Effect->Outer)
        return;
    const std::string Path = Effect->Outer->Name.GetRawString();
    FReveal Entry{ FKept(Bot.Pawn), {}, GetTickCount64() + (uint64)(Seconds * 1000.f) };
    const bool bSent = SendPawnEffect(Bot.Pawn, std::wstring(Path.begin(), Path.end()), nullptr, Seconds > 0.f ? &Entry.ID : nullptr);
    AresLog("[Sova] bot %d repere (%s): effet %s", Bot.Index, Why, bSent ? "envoye" : "ECHEC");
    if (bSent && Seconds > 0.f)
        Reveals.push_back(Entry);
}

static void TickReveals(bool bAll)
{
    for (size_t i = 0; i < Reveals.size();)
    {
        if (!bAll && GetTickCount64() < Reveals[i].Until)
        {
            ++i;
            continue;
        }
        const FReveal Done = Reveals[i];
        Reveals.erase(Reveals.begin() + i);
        AActor* Pawn = Done.Pawn.Actor();
        UActorComponent* Component = Pawn ? Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass()) : nullptr;
        if (UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr)
            SendStop(Manager, &Done.ID);
    }
}

static bool WasRevealed(AActor* Pawn, uint64 Since)
{
    auto It = RevealedAt.find(Pawn);
    return It != RevealedAt.end() && It->second >= Since;
}

// --- Fleches --------------------------------------------------------------------------------
static void SovaShock(const FVector& At)
{
    AShooterCharacter* Thrower = ThrowerOf("GameObject_Hunter_4_", At);
    AShooterPlayerController* Killer = PlayerOf(Thrower);
    AAresEquippable* Item = Thrower ? FindAbility(Thrower, "Ability_Hunter_4") : nullptr;
    auto DamageAt = [&](AShooterCharacter* Character) {
        const FVector Body = Character->K2_GetActorLocation();
        const float Distance = Distance3D(Body, At);
        if (Distance > 400.f || !IsClear(FVector(At.X, At.Y, At.Z + 15.f), Body, Character, Thrower))
            return 0.f;
        return Distance <= 150.f ? 90.f : floorf(90.f - 50.f * (Distance - 150.f) / 250.f);
    };
    int Hits = 0;
    for (FBot& Bot : Bots)
    {
        const float Damage = Bot.Pawn && !Bot.bDead ? DamageAt(Bot.Pawn) : 0.f;
        if (Damage <= 0.f)
            continue;
        ++Hits;
        HitBot(Bot, Killer, Item, Damage, false, Bot.Pawn->K2_GetActorLocation(), FVector(0.f, 0.f, 1.f));
        if (!Bot.bDead)
            Bot.NextGoal = 0;
    }
    for (AShooterPlayerController* PC : GetPlayers()) // Sova se blesse aussi avec sa fleche
    {
        const float Damage = IsPlayerDead(PC) ? 0.f : DamageAt(PC->CachedShooterCharacter);
        if (Damage > 0.f && Hurt(PC->CachedShooterCharacter, Damage, true))
            KillPlayer(PC, "sa fleche electrique");
    }
    AresLog("[Sova] fleche electrique en (%.0f %.0f %.0f): %d bot(s) touche(s)", At.X, At.Y, At.Z, Hits);
}

static AActor* SpawnForSova(const char* ClassName, const FVector& At, AActor* Owner)
{
    UClass* Class = ClassNamed(ClassName);
    AActor* Actor = Class ? SpawnActorUnfinished<AActor>(Class, At, FRotator(), Owner) : nullptr;
    AresLog("[Sova] %s cree par le GS: %d", ClassName, (int)(Actor != nullptr));
    if (!Actor)
        return nullptr;
    Actor->Instigator = ThrowerOf(ClassName, At);
    Actor->bAlwaysRelevant = true;
    FinishSpawnActor(Actor, At, FRotator());
    Actor->SetReplicates(true);
    return Actor;
}

static void AddSovaObject(AActor* Actor, char Kind, const std::string& Class)
{
    for (const FSovaObject& Known : SovaObjects)
        if (Known.Actor.Object == Actor && Known.Actor.Index == Actor->Index)
            return;
    FSovaObject Fresh;
    Fresh.Actor = FKept(Actor);
    Fresh.Kind = Kind;
    Fresh.bShock = Class.find("_4_") != std::string::npos;
    Fresh.Last = Actor->K2_GetActorLocation();
    Fresh.Born = Fresh.MovedAt = GetTickCount64();
    if (!Actor->Instigator)
        Actor->Instigator = ThrowerOf(Class, Fresh.Last);
    AresLog("[Sova] %c %s en (%.0f %.0f %.0f), lanceur=%s", Kind, Actor->GetName().c_str(), Fresh.Last.X, Fresh.Last.Y, Fresh.Last.Z, NameOf(Actor->Instigator).c_str());
    if (Kind == 'E' || Kind == 'S')
        for (FSovaObject& Arrow : SovaObjects)
            if (Arrow.Kind == 'P' && Arrow.bShock == (Kind == 'E') && Distance3D(Arrow.Last, Fresh.Last) < 900.f)
                Arrow.bBeacon = true;
    if (Kind == 'N')
        for (FSovaObject& Beacon : SovaObjects)
            if (Beacon.Kind == 'S' && Distance3D(Beacon.Last, Fresh.Last) < 300.f)
                Beacon.MovedAt = Fresh.Born; // derniere onde vue
    SovaObjects.push_back(Fresh);
}

static void FindSovaObjects()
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
            if (Class.find("Projectile_Hunter_") == 0)
                Kind = 'P';
            else if (Class.find("GameObject_Hunter_4_ExplosiveBolt") == 0)
                Kind = 'E';
            else if (Class.find("GameObject_Hunter_Q_SonarBolt") == 0)
                Kind = 'S';
            else if (Class.find("GameObject_Hunter_Q_SonarPing") == 0)
                Kind = 'N';
            else if (Class.find("GameObject_Hunter_E_Drone_RevealDart") == 0)
                Kind = 'D';
            It = Kinds.emplace(Actor->Class, Kind).first;
        }
        if (It->second && !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0)
            AddSovaObject(Actor, It->second, Actor->Class->GetName());
    };
    for (AProjectile* Projectile : GetObjectsOfClass<AProjectile>())
        Look(Projectile);
    for (AGameObject* Object : GetObjectsOfClass<AGameObject>())
        Look(Object);
}

static FBot* BotOf(AActor* Pawn)
{
    for (FBot& Bot : Bots)
        if (Pawn && Bot.Pawn == Pawn && !Bot.bDead)
            return &Bot;
    return nullptr;
}

static void TickSovaObjects()
{
    const uint64 Now = GetTickCount64();
    const bool bActive = GetGameState()->Phase == EAresGamePhase::InRound;
    // Les ajouts pendant la boucle deplacent le tableau : on travaille sur des indices.
    for (size_t i = 0; i < SovaObjects.size();)
    {
        AActor* Actor = SovaObjects[i].Actor.Actor();
        const uint64 Age = Now - SovaObjects[i].Born;
        if (Actor && SovaObjects[i].Kind == 'P')
        {
            const FVector At = Actor->K2_GetActorLocation();
            if (Distance3D(At, SovaObjects[i].Last) > 1.f)
                SovaObjects[i].MovedAt = Now;
            SovaObjects[i].Last = At;
        }
        FSovaObject Object = SovaObjects[i];
        bool bKeep = Actor != nullptr;
        switch (Object.Kind)
        {
        case 'P':
            // La fleche s'est arretee sans rien poser : le GS pose la balise ou l'explosion.
            if (!Object.bBeacon && !Object.bDone && Age > 300 && Now - Object.MovedAt > 500)
            {
                SovaObjects[i].bDone = true;
                if (bActive)
                    SpawnForSova(Object.bShock ? "GameObject_Hunter_4_ExplosiveBolt_Explosion_C" : "GameObject_Hunter_Q_SonarBolt_C", Object.Last, nullptr);
            }
            else if (!Object.bBeacon && !Object.bDone)
                bKeep = true; // on attend la balise, meme fleche detruite
            break;
        case 'E':
            if (!Object.bDone)
                bKeep = true;
            if (!Object.bDone && Age >= 560)
            {
                SovaObjects[i].bDone = true;
                if (bActive)
                    SovaShock(Object.Last);
            }
            break;
        case 'S': // une onde a 0,7 s, puis toutes les 1,6 s, trois en tout
            if (Actor && bActive && Object.Step < 3 && Age >= 700ull + 1600ull * Object.Step + 350ull)
            {
                const uint64 Expected = Object.Born + 700 + 1600ull * Object.Step;
                ++SovaObjects[i].Step;
                if (Object.MovedAt + 400 < Expected || Object.MovedAt == Object.Born)
                {
                    AresLog("[Sova] onde %d absente", Object.Step + 1);
                    SpawnForSova("GameObject_Hunter_Q_SonarPing_C", Object.Last, nullptr);
                }
            }
            break;
        case 'N': // l'onde s'etend sur 30 m en 1,9 s
            bKeep = Actor || Age < 2300; // oubliee trop tot, elle passerait pour une nouvelle
            if (bActive && Age < 2300)
                for (FBot& Bot : Bots)
                {
                    if (!Bot.Pawn || Bot.bDead || std::find(Object.Seen.begin(), Object.Seen.end(), Bot.Index) != Object.Seen.end())
                        continue;
                    const FVector Body = Bot.Pawn->K2_GetActorLocation();
                    const float Distance = Distance3D(Body, Object.Last);
                    if (Distance > 3000.f || Age < Distance / 1.6f + 150.f)
                        continue;
                    SovaObjects[i].Seen.push_back(Bot.Index);
                    if (WasRevealed(Bot.Pawn, Object.Born))
                        AresLog("[Sova] bot %d repere par le jeu", Bot.Index);
                    else if (IsClear(FVector(Object.Last.X, Object.Last.Y, Object.Last.Z + 5.f), FVector(Body.X, Body.Y, Body.Z + 60.f), Bot.Pawn, Actor))
                        Reveal(Bot, "FXC_Hunter_Q_RevealTarget_C", 1.5f, "fleche de reperage");
                }
            break;
        case 'D': // 1,2 s, puis trois silhouettes
            if (Actor && Object.Step < 3 && Age >= 1200ull * (Object.Step + 1) + 250ull)
            {
                ++SovaObjects[i].Step;
                FBot* Bot = BotOf(Actor->Owner);
                if (Bot && !WasRevealed(Bot->Pawn, Now - 700))
                    Reveal(*Bot, "FXC_Hunter_E_RevealTarget_Aimed_C", 0.f, "flechette");
            }
            break;
        }
        if (bKeep)
            ++i;
        else
            SovaObjects.erase(SovaObjects.begin() + i);
    }
}

// --- Ultime ---------------------------------------------------------------------------------
static void SovaLaser(AShooterPlayerController* PC, AAresEquippable* Item)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector Body = Character->K2_GetActorLocation();
    const FVector Eye(Body.X, Body.Y, Body.Z + (Character->BaseEyeHeight > 20.f ? Character->BaseEyeHeight : 64.f));
    const FVector Way = LookOf(PC->GetControlRotation());
    int Hits = 0;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        const FVector At = Bot.Pawn->K2_GetActorLocation();
        // Distance du rayon au corps, mesuree sur toute sa hauteur. Il traverse les murs.
        float Best = 1e9f;
        FVector Hit;
        for (float Up = -Bot.HalfHeight; Up <= Bot.HalfHeight; Up += Bot.HalfHeight / 4.f)
        {
            const FVector Point(At.X, At.Y, At.Z + Up);
            const float Along = (Point.X - Eye.X) * Way.X + (Point.Y - Eye.Y) * Way.Y + (Point.Z - Eye.Z) * Way.Z;
            if (Along < 0.f || Along > 6600.f)
                continue;
            const FVector On(Eye.X + Way.X * Along, Eye.Y + Way.Y * Along, Eye.Z + Way.Z * Along);
            const float Side = Distance3D(On, Point);
            if (Side < Best)
            {
                Best = Side;
                Hit = Point;
            }
        }
        if (Best > 176.f + 40.f)
            continue;
        ++Hits;
        const float Damage = floorf(200.f - 125.f * min(1.f, Best / 250.f)); // valeurs du blueprint
        AresLog("[Sova] laser: bot %d a %.0f du centre, %.0f degats", Bot.Index, Best, Damage);
        const uint64 Before = GetTickCount64();
        HitBot(Bot, PC, Item, Damage, false, Hit, Way);
        if (!Bot.bDead && !WasRevealed(Bot.Pawn, Before))
            Reveal(Bot, "FXC_Hunter_X_RevealTarget_C", 1.2f, "ultime");
    }
    AresLog("[Sova] laser tire: %d bot(s) touche(s)", Hits);
}

// --- Drone ----------------------------------------------------------------------------------
static void ShowPawn(AShooterPlayerController* PC) // la vue du client suit ce que le joueur conduit
{
    if (!PC->Pawn || PC->PlayerViewTarget == PC->Pawn)
        return;
    AActor* Before = PC->PlayerViewTarget;
    PC->PlayerViewTarget = PC->Pawn;
    PC->OnRep_ViewTarget(Before);
}

static void EquipDrone(AShooterCharacter* Drone, const char* Wanted) // Wanted : sort mis en main
{
    UAresInventory* Inventory = Drone->Inventory;
    if (!Inventory)
        return;
    AAresEquippable* Item = FindAbility(Drone, Wanted);
    if (!Item)
        for (int i = 0; i < Drone->StartingEquippableClasses.Num(); i++)
        {
            TSubclassOf<AAresEquippable> Class = Drone->StartingEquippableClasses[i];
            AAresEquippable* Fresh = Class ? Inventory->AuthCreateAndAddEquippable(Class) : nullptr;
            if (!Fresh)
                continue;
            if (Fresh->GetName().find(Wanted) == 0)
                Item = Fresh;
            else // reste range, mais doit repondre a sa touche
            {
                Fresh->MyPawn = Drone;
                Fresh->AttributeOwner = Drone;
                Inventory->ClientOnEquippableAdded(Fresh);
                AresLog("[Sova] sort range: %s", Fresh->GetName().c_str());
            }
        }
    AresLog("[Sova] flechette: %s, en main=%s", NameOf(Item).c_str(), NameOf(Inventory->CurrentEquippable).c_str());
    if (!Item || Inventory->CurrentEquippable == Item)
        return;
    // Meme suite que pour un joueur (SpawnDefaultPawnFor).
    Item->MyPawn = Drone;
    Item->AttributeOwner = Drone;
    Inventory->OnRep_ItemSlots();
    Drone->OnInventoryItemsChanged();
    const float Now = UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
    Inventory->SetDesiredEquippable(Item, EEquipSpeed::Instant, EEquipSource::GrantEquippable);
    Inventory->CurrentEquippable = Item;
    FPendingEquippableChange Change;
    Change.NewCurrentEquippable = Item;
    Change.Timestamp.Character = Drone;
    Change.Timestamp.RespawnNumber = 0;
    Change.Timestamp.NetTimestamp = Now;
    Inventory->EquippableChange = Change;
    Inventory->LatestDesiredEquippableSlot = Item->EquippableSlot;
    Inventory->PendingEquippableChanges.Add(Change);
    Inventory->UpdatePendingEquippableChange(Now);
    Inventory->OnRep_EquippableChange();
    Inventory->ClientOnEquippableAdded(Item);
    if (Drone->InputStateComponent)
    {
        Drone->InputStateComponent->OnEquippableChanged(Item);
        Drone->InputStateComponent->CurrentEquippableTarget = Item;
    }
}

static AShooterCharacter* FindDrone()
{
    for (AShooterCharacter* Character : GetObjectsOfClass<AShooterCharacter>())
        if (IsDrone(Character) && !Character->bActorIsBeingDestroyed && Character->GetName().find("Default__") != 0)
            return Character;
    return nullptr;
}

static AShooterCharacter* LaunchDrone(AShooterPlayerController* PC)
{
    UClass* Class = ClassNamed("Pawn_Hunter_E_Drone_Prototype_C");
    if (!Class)
        return nullptr;
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    const FVector Center = Body->K2_GetActorLocation();
    const FRotator Facing(0.f, PC->GetControlRotation().Yaw, 0.f);
    const FVector Way = LookOf(Facing);
    FVector At(Center.X, Center.Y, Center.Z + 58.f);
    for (float Ahead = 110.f; Ahead > 0.f; Ahead -= 35.f)
    {
        const FVector Try(Center.X + Way.X * Ahead, Center.Y + Way.Y * Ahead, Center.Z + 80.f);
        if (!IsClear(FVector(Center.X, Center.Y, Center.Z + 60.f), FVector(Try.X + Way.X * 40.f, Try.Y + Way.Y * 40.f, Try.Z), Body, nullptr))
            continue;
        At = Try;
        break;
    }
    AActor* Actor = SpawnActorUnfinished<AActor>(Class, At, Facing, PC);
    if (!Actor)
        return nullptr;
    Actor->Instigator = Body;
    Actor->bAlwaysRelevant = true;
    FinishSpawnActor(Actor, At, Facing);
    Actor->SetReplicates(true);
    return Actor->Cast<AShooterCharacter>();
}

static bool IsDeploying(const std::string& Name) { return Name == "FindSpawnSpotState" || Name.find("SpawnActorState") == 0 || Name.find("PossessContextActor") == 0 || Name.find("StateComponent_WaitForSpawnedCharacter") == 0; }

static void LeaveDrone(AShooterPlayerController* PC, FSova& Sova, const char* Why)
{
    AresLog("[Sova] fin du drone (%s)", Why);
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    AShooterCharacter* Drone = (AShooterCharacter*)Sova.Drone.Actor();
    if (Drone) // le blueprint d'abord : il rend aussi l'angle de vue
    {
        for (UActorComponent* Component : GetObjectsOfClass<UActorComponent>())
            if (Component->Outer == Drone && Component->Class->GetName() == "PossessableActorComponent_C")
            {
                CallSimple(Component, "Unpossess");
                break;
            }
    }
    if (PC->Pawn != Body && Body && !Body->bActorIsBeingDestroyed)
        PC->Possess(Body);
    PC->CachedShooterCharacter = Body;
    ShowPawn(PC);
    Body->ForceNetUpdate();
    AresLog("[Sova] corps repris: %d", (int)(PC->Pawn == Body));
    if (Drone && !Drone->bActorIsBeingDestroyed)
        Drone->K2_DestroyActor();
    Sova.Drone = FKept();
    Sova.PilotAt = Sova.DeployAt = Sova.DartAt = 0;
    Sova.ReturnAt = GetTickCount64();
}

static FBot* AimedBot(const FVector& Eye, const FVector& Way, AActor* Ignored)
{
    FBot* Best = nullptr;
    float BestSide = 1e9f;
    for (FBot& Bot : Bots)
    {
        if (!Bot.Pawn || Bot.bDead)
            continue;
        const FVector At = Bot.Pawn->K2_GetActorLocation();
        const float Along = (At.X - Eye.X) * Way.X + (At.Y - Eye.Y) * Way.Y + (At.Z - Eye.Z) * Way.Z;
        if (Along <= 0.f || Along > 10000.f)
            continue;
        const FVector On(Eye.X + Way.X * Along, Eye.Y + Way.Y * Along, Eye.Z + Way.Z * Along);
        const float Side = Distance2D(On, At);
        if (Side > 45.f + Along * 0.028f || fabsf(On.Z - At.Z) > Bot.HalfHeight + 20.f || Side >= BestSide || !IsClear(Eye, At, Ignored, Bot.Pawn))
            continue;
        Best = &Bot;
        BestSide = Side;
    }
    return Best;
}

static void SovaDart(AShooterPlayerController* PC, FSova& Sova)
{
    for (const FSovaObject& Object : SovaObjects)
        if (Object.Kind == 'D' && Object.Born + 600 > Sova.DartAt)
            return; // le jeu l'a deja plantee
    AActor* Drone = Sova.Drone.Actor();
    if (!Drone)
        return;
    const FVector Eye = Drone->K2_GetActorLocation();
    FVector Way = LookOf(PC->GetControlRotation());
    if (const FVector* Aim = ValueOf<FVector>(Sova.Dart.Get(), "ClientAimVector"))
        if (IsSane(*Aim) && fabsf(Aim->X * Aim->X + Aim->Y * Aim->Y + Aim->Z * Aim->Z - 1.f) < 0.1f)
            Way = *Aim;
    FBot* Best = AimedBot(Eye, Way, Drone);
    AresLog("[Sova] flechette tiree: %s", Best ? "touche" : "rate");
    if (Best)
        SpawnForSova("GameObject_Hunter_E_Drone_RevealDart_C", Best->Pawn->K2_GetActorLocation(), Best->Pawn);
}

static void TickDrone(AShooterPlayerController* PC, FSova& Sova)
{
    const uint64 Now = GetTickCount64();
    const bool bPiloting = IsDrone(PC->Pawn);
    const bool bActive = GetGameState()->Phase == EAresGamePhase::InRound && !IsPlayerDead(PC);
    if (bPiloting && !Sova.PilotAt)
    {
        Sova.PilotAt = Now;
        Sova.DeployAt = 0;
        Sova.Drone = FKept(PC->Pawn);
        AresLog("[Sova] drone pris en main: %s", PC->Pawn->GetName().c_str());
        ShowPawn(PC);
        EquipDrone((AShooterCharacter*)PC->Pawn, "Ability_Hunter_E_Drone");
    }
    if (Sova.PilotAt)
    {
        AShooterCharacter* Drone = (AShooterCharacter*)Sova.Drone.Actor();
        UDamageSectionComponent* Health = Drone ? GetSection(Drone, EDamageSectionType::Health) : nullptr;
        if (!bActive)
            LeaveDrone(PC, Sova, "manche finie ou joueur mort");
        else if (!bPiloting)
            LeaveDrone(PC, Sova, "rendu par le jeu");
        else if (!Drone || (Health && Health->MaximumLife > 1.f && Health->Life <= 0.f))
            LeaveDrone(PC, Sova, "detruit");
        else if (Now - Sova.PilotAt > 10800)
            LeaveDrone(PC, Sova, "temps ecoule");
        else if (Sova.DartAt && Now >= Sova.DartAt)
        {
            SovaDart(PC, Sova);
            Sova.DartAt = 0;
        }
        return;
    }
    if (!Sova.DeployAt || Now < Sova.DeployAt)
        return;
    Sova.DeployAt = 0;
    if (!bActive)
        return;
    AShooterCharacter* Drone = FindDrone();
    const bool bGame = Drone != nullptr;
    if (!Drone)
        Drone = LaunchDrone(PC);
    AresLog("[Sova] drone: %s (%s)", NameOf(Drone).c_str(), bGame ? "cree par le jeu, pas pris en main" : "cree par le GS");
    if (!Drone)
        return;
    AShooterCharacter* Body = PC->CachedShooterCharacter;
    PC->Possess(Drone);
    PC->CachedShooterCharacter = Body;
    Sova.Drone = FKept(Drone);
    // Le sort attend cette prise en main : on le pousse jusqu'a sa sortie.
    AAresEquippable* Item = FindAbility(Body, "Ability_Hunter_E_Deploy");
    UStateComponent* State = CurrentState(Item);
    if (UScriptStateComponent* Script = State && IsDeploying(State->GetName()) ? State->Cast<UScriptStateComponent>() : nullptr)
        Script->GoToNextState(0.f);
    if (PC->Pawn != Drone)
    {
        AresLog("[Sova] ECHEC: le drone ne se laisse pas conduire");
        Drone->K2_DestroyActor();
        Sova.Drone = FKept();
    }
}

// Le drone detruit par le jeu laisse le joueur sans personnage : GetPlayers ne le voit plus.
static void RescuePilots()
{
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->NetDriver)
        return;
    for (UNetConnection* Connection : World->NetDriver->ClientConnections)
    {
        AShooterPlayerController* PC = Connection && Connection->PlayerController ? Connection->PlayerController->Cast<AShooterPlayerController>() : nullptr;
        auto It = Sovas.find(PC);
        if (!PC || It == Sovas.end() || !It->second.PilotAt || (PC->Pawn && !PC->Pawn->bActorIsBeingDestroyed))
            continue;
        AShooterPlayerState* State = GetShooterState(PC);
        AShooterCharacter* Body = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
        if (!Body || Body->bActorIsBeingDestroyed || IsDrone(Body))
            continue;
        PC->CachedShooterCharacter = Body;
        LeaveDrone(PC, It->second, "detruit par le jeu");
    }
}

// --- Boucle ---------------------------------------------------------------------------------
static void TickSovaRecharge(AShooterPlayerController* PC, FSova& Sova)
{
    static std::unordered_map<UObject*, UResourceComponent*> Known; // une recherche par sort
    AAresEquippable* Item = FindAbility(PC->CachedShooterCharacter, "Ability_Hunter_Q");
    if (!Item)
        return;
    auto It = Known.find(Item);
    if (It == Known.end())
    {
        UResourceComponent* Found = nullptr;
        for (UEquipmentChargeComponent* Resource : GetObjectsOfClass<UEquipmentChargeComponent>())
            if (Resource->Outer == Item)
                Found = Resource;
        It = Known.emplace(Item, Found).first;
        AresLog("[Sova] charge de la fleche de reperage: %s", NameOf(Found).c_str());
    }
    UResourceComponent* Charge = It->second;
    if (!Charge || Charge->Outer != Item)
        return;
    const uint64 Now = GetTickCount64();
    const int Have = Charge->AuthResourceAmount;
    if (Have != Sova.Charges || Have > 0)
    {
        if (Have != Sova.Charges)
            AresLog("[Sova] fleche de reperage: %d", Have);
        Sova.Charges = Have;
        Sova.RechargeAt = Now + 36500; // 35 s, plus la marge laissee au minuteur du jeu
    }
    else if (Now >= Sova.RechargeAt && GetGameState()->Phase == EAresGamePhase::InRound)
    {
        SetCharges(Charge, 1);
        AresLog("[Sova] fleche de reperage rendue par le GS");
    }
}

static void HandleSovaEvent(const FSovaEvent& Event)
{
    AAresEquippable* Item = (AAresEquippable*)Event.Item.Actor();
    if (!Item)
        return;
    const std::string Name = Item->GetName();
    const bool bDart = Name.find("Ability_Hunter_E_Drone") == 0;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!(bDart ? IsDrone(PC->Pawn) : OwnsItem(PC->CachedShooterCharacter, Item)))
            continue;
        FSova& Sova = Sovas[PC];
        Sova.ScanUntil = max(Sova.ScanUntil, Event.At + 15000);
        static int Lines = 0;
        if (Lines++ < 400)
            AresLog("[Sova] %s: %s", Name.c_str(), Event.State.c_str());
        if (GetGameState()->Phase != EAresGamePhase::InRound || IsPlayerDead(PC))
            return;
        if (bDart && Event.State.find("LineTraceToCursor") != std::string::npos)
        {
            Sova.DartAt = Event.At + 150; // le temps de recevoir la visee
            Sova.Dart = FKept(ReadIf(Item, "StateComp_Hunter_E_LineTraceToCursor"));
        }
        else if (Name.find("Ability_Hunter_E_Deploy") == 0)
        {
            if (IsDeploying(Event.State) && !Sova.DeployAt && !Sova.PilotAt && Event.At - Sova.ReturnAt > 1500)
                Sova.DeployAt = Event.At + 700;
        }
        else if (Name.find("Ability_Hunter_X") == 0)
        {
            const bool bShot = Event.State == "SphereSweepTargeting_StateComponent" || Event.State == "StateComponent_Hunter_X_UltDamage";
            if (bShot && Event.At - Sova.LaserAt > 600)
            {
                Sova.LaserAt = Event.At;
                SovaLaser(PC, Item);
            }
            else if (Event.State == "TimedState_LaserTimer" && Event.At - Sova.SpentAt > 9000)
            {
                Sova.SpentAt = Event.At;
                SpendOmenUltimate(PC);
            }
        }
        return;
    }
}

static void TickSova()
{
    RescuePilots();
    const std::vector<FSovaEvent> Events = std::move(SovaEvents);
    SovaEvents.clear();
    for (const FSovaEvent& Event : Events)
        HandleSovaEvent(Event);

    const uint64 Now = GetTickCount64();
    bool bScan = false;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (PC->CachedShooterCharacter->Class->GetName().find("Hunter") != 0)
            continue;
        FSova& Sova = Sovas[PC];
        TickDrone(PC, Sova);
        TickSovaRecharge(PC, Sova);
        bScan |= Now < Sova.ScanUntil;
    }
    if (bScan)
        FindSovaObjects();
    TickSovaObjects();
    TickReveals(false);
}

static void ResetSova() // debut de manche, ou erreur
{
    SovaObjects.clear();
    SovaEvents.clear();
    RevealedAt.clear();
    TickReveals(true);
    for (auto& Pair : Sovas) // un drone en vol est rendu par TickDrone
    {
        Pair.second.DeployAt = Pair.second.DartAt = 0;
        Pair.second.Charges = -1;
    }
}

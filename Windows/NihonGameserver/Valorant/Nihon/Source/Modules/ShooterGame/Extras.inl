// Inclus par MatchFlow.cpp, apres Bots.inl : finishers, effets de pose et de desamorcage
// des bots, portes de A et B, blocage pendant la pose, vue du joueur mort.

static bool ClassHas(UObject* Object, const char* Text) { return Object && Object->Class && Object->Class->GetName().find(Text) != std::string::npos; }

// ---------------------------------------------------------------------------
// Effet du jeu joue sur un personnage, bref ou tant qu'on ne l'arrete pas (ID fourni).
// ---------------------------------------------------------------------------
static bool SendPawnEffect(AShooterCharacter* Pawn, const std::wstring& Path, UObject* Context, FEffectID* ID)
{
    const std::wstring Name = Path.substr(Path.find_last_of(L'/') + 1);
    UClass* Effect = FindObject<UClass>(Path + L"." + Name + L"_C");
    UActorComponent* Component = Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass());
    UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr;
    if (!Effect || !Manager)
    {
        AresLog("[Effet] introuvable: effet=%s gestionnaire=%s", NameOf(Effect).c_str(), NameOf(Manager).c_str());
        return false;
    }
    alignas(16) uint8 Data[0x48] = {};
    *(int32*)Data = -1; // pas d'acteur a attendre
    if (Context)
        ((void (*)(void*, UObject*))(ImageBase + 0x18E4D30))(Data, Context);
    static const uint8 Socket[0x10] = {};
    const FVector At = Pawn->K2_GetActorLocation();
    const FRotator Facing = Pawn->K2_GetActorRotation();
    if (ID)
    {
        FEffectID* Next = ((FEffectID * (*)())(ImageBase + 0x18F58B0))();
        if (++Next->EffectID <= 1)
            Next->EffectID = 2;
        *ID = *Next;
        ID->bLocalEffect = ID->bTransient = false;
        SentEffects.push_back(ID->EffectID);
    }
    SendEffect(Manager, nullptr, Effect, Data, &At, &Facing, Socket, ID, -1.f, 3);
    for (int Offset : { 0x08, 0x28 })
        if (void* Memory = *(void**)(Data + Offset))
            ((void (*)(void*))(ImageBase + 0x21BF010))(Memory);
    return true;
}

// ---------------------------------------------------------------------------
// Finisher : dernier ennemi elimine avec une arme dont le skin en possede un.
// ---------------------------------------------------------------------------
struct FFinisher { const char* Skin; const wchar_t* Effect; };
static const FFinisher Finishers[] = {
    { "hypebeast", L"/Game/Equippables/Finishers/HypeBeast/FXC_Finisher_Hypebeast_Victim" }, // Prime
    { "sovereign", L"/Game/Equippables/Finishers/Sovereign/FXC_Finisher_Sovereign_Victim" },
    { "dragon", L"/Game/Equippables/Finishers/Dragon/FXC_Finisher_Dragon_Victim" }, // Elderflame
    { "oni", L"/Game/Equippables/Finishers/Oni/FXC_Finisher_Oni_Victim" },
    { "cyberpunk", L"/Game/Equippables/Finishers/Cyberpunk/FXC_Finisher_Cyberpunk_Victim" }, // Glitchpop
};

static void PlayFinisher(FBot& Bot, UObject* Weapon)
{
    AAresEquippable* Gun = Weapon ? Weapon->Cast<AAresEquippable>() : nullptr;
    std::string Skin = NameOf(Gun ? Gun->SkinDataAsset : nullptr);
    std::transform(Skin.begin(), Skin.end(), Skin.begin(), [](unsigned char Letter) { return (char)tolower(Letter); });
    for (const FFinisher& Entry : Finishers)
    {
        const std::string Wanted = std::string(Entry.Skin) == "oni" ? "_oni_" : Entry.Skin;
        if (Skin.find(Wanted) == std::string::npos)
            continue;
        AresLog("[Finisher] %s sur %s: %s", Entry.Skin, Bot.Pawn->GetName().c_str(), SendPawnEffect(Bot.Pawn, Entry.Effect, Gun, nullptr) ? "envoye" : "ECHEC");
        return;
    }
    AresLog("[Finisher] aucun pour ce skin: %s", Skin.c_str());
}

// ---------------------------------------------------------------------------
// Bot qui pose ou desamorce : le serveur du jeu ne lance plus l'animation.
// ---------------------------------------------------------------------------
struct FUseEffect
{
    AShooterCharacter* Pawn = nullptr;
    AAresEquippable* Gun = nullptr; // cachee : il a l'outil en main
    FEffectID ID{};
};
static FUseEffect UseEffect;

static void StopUseEffect()
{
    const FUseEffect Ended = UseEffect;
    UseEffect = FUseEffect();
    FBot* Owner = nullptr;
    for (FBot& Bot : Bots)
        if (Bot.Pawn && Bot.Pawn == Ended.Pawn)
            Owner = &Bot;
    if (!Owner) // personnage deja detruit
        return;
    UActorComponent* Component = Ended.Pawn->GetComponentByClass(UEffectManagerComponent::StaticClass());
    if (UEffectManagerComponent* Manager = Component ? Component->Cast<UEffectManagerComponent>() : nullptr)
        SendStop(Manager, &Ended.ID);
    if (Ended.Gun && !Owner->bDead && Ended.Pawn->Inventory && Ended.Pawn->Inventory->CurrentEquippable == Ended.Gun)
    {
        Ended.Gun->SetActorHiddenInGame(false);
        Ended.Gun->ForceNetUpdate();
    }
}

static void TickUseEffect() // apres TickBotSpike et TickDefuse
{
    AShooterCharacter* Wanted = BotPlant.Start ? BotPlant.Character : Defuse.Start && !Defuse.PC ? Defuse.Character : nullptr;
    if (Wanted == UseEffect.Pawn)
        return;
    if (UseEffect.Pawn)
        StopUseEffect();
    if (!Wanted)
        return;
    UseEffect.Pawn = Wanted;
    const bool bPlants = BotPlant.Start != 0;
    const bool bSent = SendPawnEffect(Wanted, bPlants ? L"/Game/GameModes/Bomb/FXC_Bomb_Plant" : L"/Game/Equippables/Bomb/FXC_DefuseBomb_Defuser", nullptr, &UseEffect.ID);
    UseEffect.Gun = Wanted->Inventory ? Wanted->Inventory->CurrentEquippable : nullptr;
    if (UseEffect.Gun)
    {
        UseEffect.Gun->SetActorHiddenInGame(true);
        UseEffect.Gun->ForceNetUpdate();
    }
    AresLog("[Bot] animation de %s: %s", bPlants ? "pose" : "desamorcage", bSent ? "envoyee" : "ECHEC");
}

// ---------------------------------------------------------------------------
// Pas de saut pendant la pose ou le desamorcage (valeur repliquee). Le deplacement est
// bloque chez le client, voir InputMask.
// ---------------------------------------------------------------------------
static void TickPlantHold()
{
    static std::unordered_map<AShooterCharacter*, int32> Held;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        const bool bHold = (Plant.Start && Plant.PC == PC) || (Defuse.Start && Defuse.PC == PC) || IsPlayerDead(PC);
        auto It = Held.find(Character);
        if (bHold == (It != Held.end()))
            continue;
        if (bHold)
        {
            Held[Character] = max(1, Character->JumpMaxCount);
            Character->JumpMaxCount = 0;
        }
        else
        {
            Character->JumpMaxCount = It->second;
            Held.erase(It);
        }
        Character->ForceNetUpdate();
    }
}

// ---------------------------------------------------------------------------
// Portes. Le bouton est un objet "utilisable" : comme pour le spike, le code serveur de la
// touche d'utilisation est absent. On previent donc le blueprint du bouton nous-memes, puis
// on s'assure que la porte change d'etat et qu'elle bouge, des deux cotes.
// ---------------------------------------------------------------------------
static const char* DoorName(EAresDoorState State)
{
    static const char* Names[] = { "ouverte", "s'ouvre", "se ferme", "fermee" };
    return (uint8)State < 4 ? Names[(uint8)State] : "?";
}
static bool IsShut(EAresDoorState State) { return State == EAresDoorState::Closed || State == EAresDoorState::Closing; }

static bool IsLive(AActor* Actor) { return !Actor->bActorIsBeingDestroyed && Actor->GetName().find("Default__") != 0; }

static void SetDoor(AAresDoor* Door, EAresDoorState State, EAresDoorTransition Transition)
{
    const FAresDoorStatus Old = Door->DoorStatus;
    if (Old.DoorState == State)
        return;
    Door->AuthSetDoorStatus(State, Transition);
    const bool bNative = Door->DoorStatus.DoorState == State;
    if (!bNative)
    {
        Door->DoorStatus.DoorState = State;
        Door->DoorStatus.Transition = Transition;
        Door->OnRep_DoorStatus(Old);
    }
    Door->FlushNetDormancy();
    Door->ForceNetUpdate();
    AresLog("[Porte] %s: %s -> %s (%s)", Door->GetName().c_str(), DoorName(Old.DoorState), DoorName(State), bNative ? "natif" : "force");
}

// Vie du panneau. Le blueprint sait le casser et le remettre, mais rien ne lui retire de vie :
// le calcul des degats du serveur est absent de l'exe.
static UDamageSectionComponent* DoorLife(AAresDoor* Door)
{
    UObject** Panel = ValueOf<UObject*>(Door, "ChildRegionDamageSection"); // WindowShield (Ascent)
    if (Panel && *Panel)
        return (UDamageSectionComponent*)*Panel;
    return Door->HealthSection;
}

static UPrimitiveComponent* DoorPanel(AAresDoor* Door)
{
    for (const char* Name : { "DoorPiece1", "Door" })
        if (UObject** Panel = ValueOf<UObject*>(Door, Name))
            if (*Panel && (*Panel)->IsA(UPrimitiveComponent::StaticClass()))
                return (UPrimitiveComponent*)*Panel;
    return nullptr;
}

static bool IsBroken(AAresDoor* Door)
{
    const bool* bVisible = ValueOf<bool>(Door, "DoorIsVisible");
    return bVisible && !*bVisible;
}

// Le message part au client seulement si la fonction est un "multicast" (0x4000).
static bool IsMulticast(UObject* Object, const char* Name)
{
    UFunction* Function = Object->Class->FindFunction(Name);
    return Function && (Function->FunctionFlags & 0x4000);
}

static void BreakPanel(AAresDoor* Door) // panneau cache, son et debris
{
    UFunction* Function = Door->Class->FindFunction("DestroyDoorPiece");
    UPrimitiveComponent* Panel = DoorPanel(Door);
    if (!Function || !Panel)
        return;
    alignas(16) uint8 Parms[0x100] = {};
    *(UObject**)Parms = Panel;
    Door->ProcessEvent(Function, Parms);
}

// Le tir en cours, pour passer par RunGuarded (fonction sans parametre).
struct FDoorShot { AShooterCharacter* Shooter; FVector Eye, Dir; const FGunInfo* Gun; float Damage, Range; };
static FDoorShot DoorShot;

static void HitDoorUnsafe()
{
    const FVector& Eye = DoorShot.Eye;
    const FVector& Dir = DoorShot.Dir;
    const FVector End(Eye.X + Dir.X * DoorShot.Range, Eye.Y + Dir.Y * DoorShot.Range, Eye.Z + Dir.Z * DoorShot.Range);
    AAresDoor* Best = nullptr;
    float BestDistance = 1e9f;
    for (AAresDoor* Door : GetObjectsOfClass<AAresDoor>())
    {
        UPrimitiveComponent* Panel = IsLive(Door) && !IsBroken(Door) ? DoorPanel(Door) : nullptr;
        if (!Panel)
            continue;
        FVector At, Normal;
        FName Bone;
        FHitResult Hit{};
        if (!Panel->K2_LineTraceComponent(Eye, End, false, false, false, &At, &Normal, &Bone, &Hit) &&
            !Panel->K2_LineTraceComponent(Eye, End, true, false, false, &At, &Normal, &Bone, &Hit))
            continue;
        const float Distance = sqrtf((At.X - Eye.X) * (At.X - Eye.X) + (At.Y - Eye.Y) * (At.Y - Eye.Y) + (At.Z - Eye.Z) * (At.Z - Eye.Z));
        const FVector Before(At.X - Dir.X * 6.f, At.Y - Dir.Y * 6.f, At.Z - Dir.Z * 6.f);
        if (Distance >= BestDistance || (Distance > 12.f && !IsClear(Eye, Before, DoorShot.Shooter, Door)))
            continue;
        Best = Door;
        BestDistance = Distance;
    }
    if (!Best)
        return;
    UDamageSectionComponent* Section = DoorLife(Best);
    if (!Section)
    {
        AresLog("[Porte] %s touchee mais sans vie connue", Best->GetName().c_str());
        return;
    }
    const float Damage = DoorShot.Gun ? floorf(GunDamage(*DoorShot.Gun, BestDistance)) : DoorShot.Damage;
    const float Before = Section->Life;
    SetLife(Section, max(0.f, Before - Damage));
    Best->FlushNetDormancy();
    Best->ForceNetUpdate();
    AresLog("[Porte] %s touchee: %.0f -> %.0f / %.0f", Best->GetName().c_str(), Before, Section->Life, Section->MaximumLife);
    if (Section->Life > 0.f)
        return;
    BreakPanel(Best);
    CallSimple(Best, "DestroyDoor");
    if (bool* bVisible = ValueOf<bool>(Best, "DoorIsVisible"))
        if (*bVisible) // secours : valeur repliquee, le client cache la porte
        {
            *bVisible = false;
            CallSimple(Best, "OnRep_DoorIsVisible");
        }
    Best->ForceNetUpdate();
    AresLog("[Porte] %s DETRUITE (messages: panneau=%d porte=%d)", Best->GetName().c_str(), IsMulticast(Best, "DestroyDoorPiece"), IsMulticast(Best, "DestroyDoor"));
}

static void HitDoor(AShooterCharacter* Shooter, const FVector& Eye, const FVector& Dir, const FGunInfo* Gun, float Damage, float Range) // Bots.inl
{
    static bool bBroken = false;
    if (bBroken)
        return;
    DoorShot = { Shooter, Eye, Dir, Gun, Damage, Range };
    if (!RunGuarded(HitDoorUnsafe))
    {
        bBroken = true;
        AresLog("[Porte] ERREUR : degats sur les portes coupes");
    }
}

static void RepairDoor(AAresDoor* Door)
{
    UDamageSectionComponent* Section = DoorLife(Door);
    const bool bBroken = IsBroken(Door);
    if (!Section || (!bBroken && Section->Life >= Section->MaximumLife))
        return;
    SetLife(Section, Section->MaximumLife);
    Section->bAlive = true;
    if (bBroken)
    {
        CallSimple(Door, "OnAuthRoundBegin");    // visible et vivante
        CallSimple(Door, "MulticastRoundBegin"); // collisions
        if (bool* bDestroyed = ValueOf<bool>(Door, "isDestroyed"))
            *bDestroyed = false;
    }
    Door->FlushNetDormancy();
    Door->ForceNetUpdate();
    AresLog("[Porte] %s reparee, vie=%.0f, visible=%d", Door->GetName().c_str(), Section->Life, !IsBroken(Door));
}

struct FDoorView
{
    EAresDoorState State;
    float Pos; // 0 fermee, 1 ouverte
    uint64 Arrived;
    float Life = -1.f;
    bool bBroken = false;
};

static void DriveDoorsUnsafe()
{
    static std::vector<AAresDoor*> Doors;
    static std::unordered_map<AAresDoor*, FDoorView> Views;
    static UWorld* Known = nullptr;
    static uint64 NextList = 0, Last = 0;
    const uint64 Now = GetTickCount64();
    const float DeltaTime = min(0.1f, (Now - Last) / 1000.f);
    if (Now == Last)
        return;
    Last = Now;
    const bool bServer = GetGameMode() != nullptr;
    if (Known != UWorld::GetWorld())
    {
        Known = UWorld::GetWorld();
        Doors.clear();
        Views.clear();
        NextList = Now + 3000;
        return;
    }
    if (Now >= NextList)
    {
        NextList = Now + 2000;
        Doors.clear();
        for (AAresDoor* Door : GetObjectsOfClass<AAresDoor>())
            if (IsLive(Door))
                Doors.push_back(Door);
    }
    for (AAresDoor* Door : Doors)
    {
        if (Door->bActorIsBeingDestroyed)
            continue;
        const EAresDoorState State = Door->DoorStatus.DoorState;
        const float Target = IsShut(State) ? 0.f : 1.f;
        auto It = Views.find(Door);
        if (It == Views.end())
        {
            UDamageSectionComponent* Section = DoorLife(Door);
            Views[Door] = { State, Target, 0, Section ? Section->Life : -1.f, IsBroken(Door) };
            AresLog("[Porte] vue: %s %s, position=%.2f, vie=%.0f, panneau=%s", Door->GetName().c_str(), DoorName(State), Door->LocalDoorPos, Section ? Section->Life : -1.f, NameOf(DoorPanel(Door)).c_str());
            continue;
        }
        FDoorView& View = It->second;
        if (!bServer)
        {
            UDamageSectionComponent* Section = DoorLife(Door);
            if (Section && Section->Life != View.Life)
            {
                AresLog("[Porte] %s chez le client: vie %.0f -> %.0f", Door->GetName().c_str(), View.Life, Section->Life);
                View.Life = Section->Life;
                CallSimple(Door, "UpdateChunksColor"); // la porte rougit
            }
        }
        const bool bBroken = IsBroken(Door);
        if (bBroken != View.bBroken)
        {
            View.bBroken = bBroken;
            if (!bServer)
            {
                AresLog("[Porte] %s chez le client: %s", Door->GetName().c_str(), bBroken ? "detruite" : "remise");
                if (bBroken && !IsMulticast(Door, "DestroyDoorPiece"))
                    BreakPanel(Door);
            }
            if (!bBroken) // la remise en place a pu la deplacer
                Door->OnDoorMoved(DeltaTime, View.Pos);
        }
        if (State == EAresDoorState::Invalid)
            continue;
        const bool bMoving = State == EAresDoorState::Opening || State == EAresDoorState::Closing;
        if (State != View.State)
        {
            const bool bWasMoving = View.State == EAresDoorState::Opening || View.State == EAresDoorState::Closing;
            if (!bServer)
                AresLog("[Porte] %s chez le client: %s, position=%.2f", Door->GetName().c_str(), DoorName(State), Door->LocalDoorPos);
            if (!bMoving && !bWasMoving && View.Pos != Target) // remise en place d'un coup
            {
                View.Pos = Door->LocalDoorPos = Target;
                Door->OnDoorMoved(DeltaTime, Target);
            }
            View.State = State;
            View.Arrived = 0;
        }
        if (View.Pos != Target)
        {
            const float Time = Target > 0.f ? Door->DoorOpenTime : Door->DoorCloseTime;
            const float Step = DeltaTime / (Time > 0.1f && Time < 30.f ? Time : 3.f);
            View.Pos = View.Pos < Target ? min(Target, View.Pos + Step) : max(Target, View.Pos - Step);
            Door->LocalDoorPos = View.Pos;
            Door->OnDoorMoved(DeltaTime, View.Pos);
            continue;
        }
        if (!bServer || !bMoving)
            continue;
        if (!View.Arrived)
            View.Arrived = Now;
        else if (Now - View.Arrived > 200)
            SetDoor(Door, Target > 0.f ? EAresDoorState::Open : EAresDoorState::Closed, EAresDoorTransition::MoveTo);
    }
}

static void PressSwitchUnsafe()
{
    static std::unordered_map<AShooterPlayerController*, uint64> Handled;
    static std::unordered_map<AActor*, uint64> LastUse;
    const uint64 Now = GetTickCount64();
    AShooterGameState* GameState = GetGameState();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        auto It = UsePressedAt.find(PC);
        if (It == UsePressedAt.end() || Handled[PC] == It->second)
            continue;
        Handled[PC] = It->second;
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        if (IsPlayerDead(PC) || Plant.Start || GameState->Phase != EAresGamePhase::InRound)
            continue;

        const FVector Body = Character->K2_GetActorLocation();
        UUsableComponent* Best = nullptr;
        float BestDistance = 260.f;
        for (UUsableComponent* Usable : GetObjectsOfClass<UUsableComponent>())
        {
            AActor* Owner = Usable->GetOwner();
            if (!Owner || !ClassHas(Owner, "Switch") || !IsLive(Owner))
                continue;
            const FVector At = Owner->K2_GetActorLocation();
            const float Distance = Distance2D(Body, At);
            if (Distance >= BestDistance || fabsf(Body.Z - At.Z) > 250.f)
                continue;
            Best = Usable;
            BestDistance = Distance;
        }
        if (!Best)
            continue;
        AActor* Switch = Best->GetOwner();
        bool bAnyDoor = false;
        if (TArray<AActor*>* Targets = ValueOf<TArray<AActor*>>(Switch, "InteractableObjects"))
            for (AActor* Target : *Targets)
                if (AAresDoor* Door = Target ? Target->Cast<AAresDoor>() : nullptr)
                    bAnyDoor |= !IsBroken(Door);
        if (!bAnyDoor)
        {
            AresLog("[Porte] %s: porte detruite", Switch->GetName().c_str());
            continue;
        }
        if (LastUse.count(Switch) && Now - LastUse[Switch] < 5000) // meme attente que le blueprint
        {
            AresLog("[Porte] %s: trop tot", Switch->GetName().c_str());
            continue;
        }
        LastUse[Switch] = Now;

        std::vector<AAresDoor*> Doors;
        std::vector<bool> Shut;
        if (TArray<AActor*>* Targets = ValueOf<TArray<AActor*>>(Switch, "InteractableObjects"))
            for (AActor* Target : *Targets)
                if (AAresDoor* Door = Target ? Target->Cast<AAresDoor>() : nullptr)
                {
                    Doors.push_back(Door);
                    Shut.push_back(IsShut(Door->DoorStatus.DoorState));
                }
        AresLog("[Porte] bouton %s, distance %.0f, portes=%d", Switch->GetName().c_str(), BestDistance, (int)Doors.size());
        UInteractableUserComponent* User = GetUser(Character);
        if (User)
            Broadcast(&Best->OnUseSuccessful, &User); // son et animation du bouton
        // Le blueprint compte ses appuis de son cote : c'est l'etat vu avant l'appui qui decide.
        for (size_t i = 0; i < Doors.size(); i++)
        {
            const bool bNowShut = IsShut(Doors[i]->DoorStatus.DoorState);
            if (bNowShut == Shut[i])
                SetDoor(Doors[i], Shut[i] ? EAresDoorState::Opening : EAresDoorState::Closing, EAresDoorTransition::MoveTo);
            else
                AresLog("[Porte] %s: %s (blueprint)", Doors[i]->GetName().c_str(), DoorName(Doors[i]->DoorStatus.DoorState));
        }
    }
}

static void DriveDoors()
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(DriveDoorsUnsafe))
    {
        bBroken = true;
        AresLog("[Porte] ERREUR : mouvement des portes coupe");
    }
}

static void TickDoors() // serveur
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(PressSwitchUnsafe))
    {
        bBroken = true;
        AresLog("[Porte] ERREUR : boutons coupes");
    }
    DriveDoors();
}

static void ResetDoors() // debut de manche
{
    for (AAresDoor* Door : GetObjectsOfClass<AAresDoor>())
        if (IsLive(Door))
        {
            RepairDoor(Door);
            if (!Door->bResetOnRound || Door->DoorStatus.DoorState == EAresDoorState::Invalid)
                continue;
            SetDoor(Door, Door->InitialDoorState == EAresInitialDoorState::Closed ? EAresDoorState::Closed : EAresDoorState::Open, EAresDoorTransition::PopTo);
        }
}

// ---------------------------------------------------------------------------
// Client : touches bloquees et vue du joueur mort. Le jeu recalcule son masque a chaque
// image ; on le filtre a la lecture. Bits : 1 deplacement, 2 visee, 4 armes, 8 sorts,
// 16 objets du decor.
// ---------------------------------------------------------------------------
static void* BlockedPC = nullptr;
static uint8 BlockedInputs = 0;

static uint8 (*InputMaskOG)(void* PC);
static uint8 InputMask(void* PC) { return *(uint8*)(__int64(PC) + 0x8C0) & ~(PC == BlockedPC ? BlockedInputs : 0); }
static bool (*MayMoveOG)(void* PC);
static bool MayMove(void* PC) { return InputMask(PC) & 1; }

static AActor* FindBombOnClient()
{
    // La bombe posee est une TimedBomb_C, fille de PlantedBomb_C.
    static std::unordered_map<UClass*, bool> IsBomb;
    for (AActor* Actor : GetObjectsOfClass<AActor>())
    {
        auto It = IsBomb.find(Actor->Class);
        if (It == IsBomb.end())
        {
            bool bBomb = false;
            for (UStruct* Class = Actor->Class; Class && !bBomb; Class = Class->Super)
                bBomb = Class->GetName() == "PlantedBomb_C";
            It = IsBomb.emplace(Actor->Class, bBomb).first;
        }
        if (It->second && IsLive(Actor))
            return Actor;
    }
    return nullptr;
}

// Camera posee derriere le corps du joueur mort, rapprochee si un mur gene.
static ACameraActor* SpawnBodyCamera(AShooterPlayerController* PC, AShooterCharacter* Character)
{
    const FVector At = Character->K2_GetActorLocation();
    const float Yaw = PC->GetControlRotation().Yaw * 0.01745329f;
    const FVector Head(At.X, At.Y, At.Z + 40.f);
    FVector Best(At.X, At.Y, At.Z + 110.f);
    for (float Back = 300.f; Back >= 60.f; Back -= 40.f)
    {
        const FVector Try(At.X - cosf(Yaw) * Back, At.Y - sinf(Yaw) * Back, At.Z + 60.f + Back * 0.45f);
        if (!IsClear(Head, Try, Character, nullptr))
            continue;
        Best = FVector(Head.X + (Try.X - Head.X) * 0.92f, Head.Y + (Try.Y - Head.Y) * 0.92f, Head.Z + (Try.Z - Head.Z) * 0.92f); // pas colle au mur
        break;
    }
    const FRotator Look = UKismetMathLibrary::FindLookAtRotation(Best, FVector(At.X, At.Y, At.Z - 50.f));
    AActor* Actor = SpawnActor(ACameraActor::StaticClass(), Best, Look, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    ACameraActor* Camera = Actor ? Actor->Cast<ACameraActor>() : nullptr;
    if (Camera && Camera->CameraComponent)
        Camera->CameraComponent->bConstrainAspectRatio = 0; // sinon bandes noires
    return Camera;
}

static void ShowActor(AShooterPlayerController* PC, AActor* Target, float Time)
{
    PC->SetViewTargetWithBlend(Target, Time, EViewTargetBlendFunction::VTBlend_EaseInOut, 2.f, false);
}

// Interrupteur "camera 3e personne" lu par IsFirstPerson (0x1CF6730) : allume, le jeu cache
// lui-meme les bras et montre le corps.
static uint8& ThirdPerson(AShooterCharacter* Character) { return *(uint8*)(__int64(Character) + 0xEA8); }

// Corps du joueur mort. Pour le jeu il vit encore : l'animation de mort peut etre coupee et
// le corps se relever. On la relance couchee, et on cache le corps s'il reste debout.
struct FOwnBody
{
    AShooterCharacter* Character = nullptr;
    UAnimMontage* Montage = nullptr;
    AActor* Item = nullptr; // arme ou sort en main, cache avec lui
    int ItemIndex = -1, Index = -1; // Index : du personnage
    uint64 Next = 0;
    int Replays = 0;
    bool bHidden = false, bMeasured = false;
};
static FOwnBody OwnBody;

static void HideOwnItem()
{
    UAresInventory* Inventory = OwnBody.Character->Inventory;
    AActor* Item = Inventory ? Inventory->CurrentEquippable : nullptr;
    if (!Item || Item == OwnBody.Item || Item->bHidden)
        return;
    if (OwnBody.Item && UObject::GObjects->GetByIndex(OwnBody.ItemIndex) == OwnBody.Item)
        OwnBody.Item->SetActorHiddenInGame(false);
    OwnBody.Item = Item;
    OwnBody.ItemIndex = Item->Index;
    Item->SetActorHiddenInGame(true);
    AresLog("[Corps] %s cache", Item->GetName().c_str());
}

static void HideOwnBody(const char* Why)
{
    if (OwnBody.bHidden)
        return;
    OwnBody.bHidden = true;
    OwnBody.Character->SetActorHiddenInGame(true);
    AresLog("[Corps] cache (%s)", Why);
}

static void RestoreOwnBody()
{
    const bool bExists = OwnBody.Character && UObject::GObjects->GetByIndex(OwnBody.Index) == OwnBody.Character && !OwnBody.Character->bActorIsBeingDestroyed;
    if (OwnBody.Item && UObject::GObjects->GetByIndex(OwnBody.ItemIndex) == OwnBody.Item && !OwnBody.Item->bActorIsBeingDestroyed)
        OwnBody.Item->SetActorHiddenInGame(false);
    if (bExists && OwnBody.bHidden)
        OwnBody.Character->SetActorHiddenInGame(false);
    OwnBody = FOwnBody();
}

static void WatchOwnBody(uint64 DeadAt, bool bOnBomb)
{
    const uint64 Now = GetTickCount64();
    AShooterCharacter* Character = OwnBody.Character;
    if (!Character || Now < OwnBody.Next)
        return;
    OwnBody.Next = Now + 50;
    HideOwnItem();
    if (bOnBomb)
        HideOwnBody("vue sur le spike");
    UAnimInstance* Anim = Character->Mesh ? Character->Mesh->GetAnimInstance() : nullptr;
    if (OwnBody.bHidden || !Anim)
        return;
    if (!OwnBody.Montage)
    {
        OwnBody.Montage = Anim->GetCurrentActiveMontage();
        if (!OwnBody.Montage)
            HideOwnBody("aucune animation de mort");
        return;
    }
    if (!Anim->Montage_IsPlaying(OwnBody.Montage) || Anim->GetCurrentActiveMontage() != OwnBody.Montage)
    {
        if (OwnBody.Replays < 5)
            AresLog("[Corps] animation de mort coupee par %s, relancee", NameOf(Anim->GetCurrentActiveMontage()).c_str());
        if (++OwnBody.Replays > 40)
            HideOwnBody("animation toujours coupee");
        OwnBody.Montage->bEnableAutoBlendOut = false;
        Anim->Montage_Play(OwnBody.Montage, 1.f, EMontagePlayReturnType::MontageLength, min((Now - DeadAt) / 1000.f, max(0.f, OwnBody.Montage->SequenceLength - 0.05f)), true);
    }
    if (OwnBody.bMeasured || Now - DeadAt < 1600)
        return;
    OwnBody.bMeasured = true; // la tete est-elle vraiment au sol ?
    const float Feet = Character->K2_GetActorLocation().Z - 90.f;
    float Head = -1.f;
    for (int i = 0; i < Character->Mesh->GetNumBones() && Head < 0.f; i++)
    {
        const FName Bone = Character->Mesh->GetBoneName(i);
        std::string Name = Bone.ToString();
        std::transform(Name.begin(), Name.end(), Name.begin(), [](unsigned char Letter) { return (char)tolower(Letter); });
        if (Name == "head")
            Head = max(0.f, Character->Mesh->GetSocketLocation(Bone).Z - Feet);
    }
    AresLog("[Corps] tete a %.0f du sol, animation relancee %d fois", Head, OwnBody.Replays);
    if (Head > 95.f)
        HideOwnBody("reste debout");
}

// Bras de premiere personne d'un autre joueur. Le jeu ne les place que pour son propre personnage :
// suspendus sous l'oeil, ils tournent autour de lui avec le regard. Ailleurs ils restent au centre
// du corps, soit 90 cm au-dessus de la vue. Hauteur mesuree en jeu debout et accroupi : 167,4.
static float ArmsDrop(AShooterCharacter* Mate, float& Sway)
{
    alignas(16) FTransform Now{}, Rest{}; // os de la camera : pose actuelle, pose de reference
    ((void (*)(AShooterCharacter*, FTransform*, FTransform*))(ImageBase + 0x1CF0BD0))(Mate, &Now, &Rest);
    const bool bKnown = Rest.Translation.Z > 140.f && Rest.Translation.Z < 190.f;
    Sway = bKnown && fabsf(Now.Translation.Z - Rest.Translation.Z) < 30.f ? Now.Translation.Z - Rest.Translation.Z : 0.f;
    return bKnown ? Rest.Translation.Z : 167.4f;
}

static void PlaceArms(AShooterCharacter* Mate, float EyeHeight, float Pitch)
{
    if (!Mate->Mesh1P || !Mate->Mesh1P->SkeletalMesh)
        return;
    float Sway = 0.f;
    const float Drop = ArmsDrop(Mate, Sway), Angle = Pitch * 0.01745329f;
    FRotator Turn{};
    Turn.Pitch = Pitch;
    // l'oeil suit l'animation (Sway), pas les bras
    Mate->Mesh1P->K2_SetRelativeLocationAndRotation(FVector(sinf(Angle) * Drop, 0.f, EyeHeight - Sway - cosf(Angle) * Drop), Turn, false, nullptr, true);
}

// Pov du coequipier : notre camera, posee devant ses yeux et tournee comme lui a chaque image.
// Passer par la camera de son personnage donnait une image floue, qui restait cassee ensuite.
static void FollowMate(ACameraActor* Camera, AShooterCharacter* Mate)
{
    auto It = Smooths.find(Mate);
    const bool bSmooth = It != Smooths.end() && It->second.Index == Mate->Index;
    const FVector At = bSmooth ? It->second.Shown : Mate->K2_GetActorLocation();
    FRotator Look{};
    Look.Yaw = bSmooth ? It->second.Yaw : Mate->K2_GetActorRotation().Yaw;
    Look.Pitch = bSmooth ? It->second.Pitch : 0.f;
    if (FirstPersonMate == Mate && bSmooth && It->second.bEye)
    {
        const FVector& Offset = It->second.Eye;
        Camera->K2_SetActorLocationAndRotation(FVector(At.X + Offset.X, At.Y + Offset.Y, At.Z + Offset.Z), Look, false, nullptr, true);
        PlaceArms(Mate, Offset.Z, Look.Pitch);
        return;
    }
    const float Eye = Mate->BaseEyeHeight > 15.f && Mate->BaseEyeHeight < 100.f ? Mate->BaseEyeHeight : 64.f;
    const float Yaw = Look.Yaw * 0.01745329f;
    Camera->K2_SetActorLocationAndRotation(FVector(At.X + cosf(Yaw) * 28.f, At.Y + sinf(Yaw) * 28.f, At.Z + Eye + 4.f), Look, false, nullptr, true);
}

static void DescribeArms(AShooterCharacter* Mate) // controle, une seconde apres le passage sur sa pov
{
    AAresEquippable* Item = Mate->Inventory ? Mate->Inventory->CurrentEquippable : nullptr;
    auto It = Smooths.find(Mate);
    const FVector Eye = It != Smooths.end() ? It->second.Eye : FVector(0.f, 0.f, 0.f);
    if (Mate->Mesh1P)
    {
        float Sway = 0.f;
        const float Drop = ArmsDrop(Mate, Sway);
        const FVector& At = Mate->Mesh1P->RelativeLocation;
        AresLog("[Bras] places en (%.0f %.0f %.0f), hauteur %.1f, animation %.1f", At.X, At.Y, At.Z, Drop, Sway);
    }
    AresLog("[Bras] %s: premiere personne=%d, bras visibles=%d, corps visible=%d, arme %s visible=%d, oeil (%.0f %.0f %.0f)%s", Mate->GetName().c_str(), (int)*(uint8*)(__int64(Mate) + 0xC83),
        Mate->Mesh1P ? (int)Mate->Mesh1P->IsVisible() : -1, Mate->Mesh ? (int)Mate->Mesh->IsVisible() : -1, NameOf(Item).c_str(), Item && Item->Mesh1P ? (int)Item->Mesh1P->IsVisible() : -1,
        Eye.X, Eye.Y, Eye.Z, It != Smooths.end() && It->second.bEye ? "" : " refuse");
}

static ACameraActor* SpawnMateCamera(AShooterCharacter* Mate)
{
    AActor* Actor = SpawnActor(ACameraActor::StaticClass(), Mate->K2_GetActorLocation(), Mate->K2_GetActorRotation(), nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    ACameraActor* Camera = Actor ? Actor->Cast<ACameraActor>() : nullptr;
    if (Camera && Camera->CameraComponent)
    {
        Camera->CameraComponent->bConstrainAspectRatio = 0;
        Camera->CameraComponent->SetFieldOfView(103.f);
        FollowMate(Camera, Mate);
    }
    AresLog("[Camera] pov de %s: %s", Mate->GetName().c_str(), Camera ? "ok" : "ECHEC");
    return Camera;
}
static void ClientSelfUnsafe()
{
    static AShooterCharacter* Watched = nullptr; // coequipier regarde apres sa propre mort
    static ACameraActor* MateCamera = nullptr;
    static AShooterCharacter* Known = nullptr;
    static UInteractableUserComponent* User = nullptr;
    static uint64 DeadAt = 0, NextLook = 0;
    static bool bWatching = false, bTickMode = false, bFell = false, bCrouched = false;
    static AActor* Camera = nullptr; // vue sur le corps, puis a l'endroit du spike
    static uint64 BombAt = 0;        // vue passee sur le spike
    static bool bParked = false;     // camera laissee sur place : le spike peut disparaitre
    static FRotator Facing;          // regard au moment de la mort

    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    AShooterCharacter* Character = PC && PC->Pawn ? PC->Pawn->Cast<AShooterCharacter>() : nullptr;
    BlockedPC = PC;
    if (IsDrone(Character)) // une camera n'a qu'un point de vie : ce n'est pas un joueur mort
    {
        BlockedInputs = 0;
        return;
    }
    if (Character != Known)
    {
        RestoreOwnBody();
        Watched = FirstPersonMate = nullptr;
        MateCamera = nullptr; // comme Camera ci-dessous
        if (bWatching && PC)
        {
            PC->bTickViewTargetModeEnabled = bTickMode;
            if (Character)
                ShowActor(PC, Character, 0.f);
        }
        Camera = nullptr; // l'ancienne part avec la carte ou reste sans effet
        Known = Character;
        User = Character ? GetUser(Character) : nullptr;
        DeadAt = 0;
        bWatching = bFell = bCrouched = bParked = false;
        BombAt = 0;
        BlockedInputs = 0;
    }
    if (!Character || !Character->DamageHandler)
        return;

    UUsableComponent* Used = User && User->CurrentUsingInfo.UseFinishType == EUseFinishType::InUse ? User->CurrentUsingInfo.CurrentUsingComponent : nullptr;
    const UDamageSectionComponent* Health = nullptr;
    for (UDamageSectionComponent* Section : Character->DamageHandler->DamageSections)
        if (Section && Section->Type == EDamageSectionType::Health)
            Health = Section;
    const bool bNative = IsNativelyDead(Character);
    const bool bDead = bNative || (Health && Health->Life > 0.f && Health->Life <= 1.f); // valeur reservee par Hurt
    const uint8 Blocked = bDead ? 0x1F : Used ? 1 : 0;
    if (Blocked != BlockedInputs)
        AresLog("[Joueur] touches bloquees: %02X (%s)", Blocked, bDead ? "mort" : Used ? "pose ou desamorcage" : "libre");
    BlockedInputs = Blocked;

    // Pose et desamorcage : le client conduit son personnage, c'est donc lui qui s'accroupit.
    const bool bCrouch = Used && !bDead;
    if (bCrouch || bCrouched)
        SetForceCrouch(Character, bCrouch);
    if (bCrouch != bCrouched)
        AresLog("[Joueur] accroupi de force: %d", (int)bCrouch);
    bCrouched = bCrouch;

    const uint64 Now = GetTickCount64();
    static uint64 BackAt = 0; // controle de la vue apres le retour
    static uint64 ArmsAt = 0;
    AShooterPlayerState* OwnState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    if (!bDead)
    {
        FirstPersonMate = nullptr;
        ArmsAt = 0;
        if (DeadAt && OwnState)
            ShowAlive(OwnState, true);
        if (BackAt && Now - BackAt > 1000 && PC->PlayerCameraManager)
        {
            BackAt = 0;
            const FVector Eye = PC->PlayerCameraManager->GetCameraLocation(), Body = Character->K2_GetActorLocation();
            AresLog("[Camera] apres le retour: vue sur %s, a %.0f cm du corps, champ %.0f", NameOf(PC->GetViewTarget()).c_str(), Distance2D(Eye, Body) + fabsf(Eye.Z - Body.Z), PC->PlayerCameraManager->GetFOVAngle());
            if (PC->GetViewTarget() != Character)
                ShowActor(PC, Character, 0.f);
        }
        if (DeadAt)
        {
            if (bWatching)
            {
                PC->bTickViewTargetModeEnabled = bTickMode;
                ShowActor(PC, Character, 0.f);
            }
            ThirdPerson(Character) = 0;
            if (PC->PlayerCameraManager)
                PC->PlayerCameraManager->StopCameraFade(); // aucun ecran noir ne survit au retour
            if (MateCamera)
                MateCamera->K2_DestroyActor();
            MateCamera = nullptr;
            Watched = nullptr;
            BackAt = Now;
            if (UAnimInstance* Anim = bFell && Character->Mesh ? Character->Mesh->GetAnimInstance() : nullptr)
                Anim->Montage_Stop(0.1f, nullptr);
            RestoreOwnBody();
            if (Camera)
                Camera->K2_DestroyActor();
            Camera = nullptr;
            AresLog("[Camera] retour au personnage");
        }
        DeadAt = BombAt = 0;
        bWatching = bFell = bParked = false;
        const AShooterGameState* State = UWorld::GetWorld()->GameState ? UWorld::GetWorld()->GameState->Cast<AShooterGameState>() : nullptr;
        if (Character->bHidden && State && State->Phase == EAresGamePhase::RoundStarting) // cache par un effet de mort
        {
            Character->SetActorHiddenInGame(false);
            AresLog("[Corps] personnage rendu visible");
        }
        return;
    }
    if (!DeadAt)
    {
        DeadAt = Now;
        NextLook = Now + 100;
        Facing = PC->GetControlRotation();
        AresLog("[Camera] joueur mort");
    }
    // La souris ne tourne plus le corps. Au retour au depart, le regard est rendu au jeu.
    AShooterGameState* GameState = UWorld::GetWorld()->GameState ? UWorld::GetWorld()->GameState->Cast<AShooterGameState>() : nullptr;
    if (GameState && (GameState->Phase == EAresGamePhase::InRound || GameState->Phase == EAresGamePhase::RoundEnding))
        PC->SetControlRotation(Facing);
    if (bWatching && PC->GetViewTarget() != Character)
        ThirdPerson(Character) = 1;
    if (bWatching && OwnState) // son propre portrait en haut ; une nouvelle fiche du GS peut le redire vivant
        ShowAlive(OwnState, false);
    if (bFell)
        WatchOwnBody(DeadAt, BombAt && Now - BombAt > 250);
    if (BombAt && !bParked && Now - BombAt > 900 && PC->PlayerCameraManager && PC->GetViewTarget() != Camera)
    {
        // Le spike desamorce est detruit et emmenerait la vue avec lui : on laisse une
        // camera exactement au meme endroit, jusqu'a la manche suivante.
        const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
        const FRotator Look = PC->PlayerCameraManager->GetCameraRotation();
        const float Fov = PC->PlayerCameraManager->GetFOVAngle();
        AActor* Old = Camera;
        AActor* Fresh = SpawnActor(ACameraActor::StaticClass(), Eye, Look, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        ACameraActor* Placed = Fresh ? Fresh->Cast<ACameraActor>() : nullptr;
        if (Placed && Placed->CameraComponent)
        {
            Placed->CameraComponent->bConstrainAspectRatio = 0;
            if (Fov > 10.f)
                Placed->CameraComponent->SetFieldOfView(Fov);
            Camera = Placed;
            ShowActor(PC, Camera, 0.f);
            if (Old)
                Old->K2_DestroyActor();
        }
        bParked = true;
        AresLog("[Camera] posee au spike: %s en (%.0f %.0f %.0f)", Placed ? "ok" : "ECHEC", Eye.X, Eye.Y, Eye.Z);
    }
    if (Watched && MateCamera) // chaque image ; s'il disparait ou meurt, la suite choisit une autre vue
    {
        if (FindLivingMate(PC, Watched) == Watched)
        {
            FollowMate(MateCamera, Watched);
            if (ArmsAt && Now >= ArmsAt)
            {
                ArmsAt = 0;
                DescribeArms(Watched);
            }
        }
        else
            NextLook = 0;
    }
    if (Now < NextLook)
        return;
    NextLook = Now + 500;

    // D'abord son propre corps qui tombe, puis la pov d'un coequipier en vie, sinon le spike.
    AShooterCharacter* Mate = Now - DeadAt > 3000 ? FindLivingMate(PC, Watched) : nullptr;
    AActor* Bomb = !Mate && !bParked && Now - DeadAt > 3000 ? FindBombOnClient() : nullptr;
    if (!Bomb && !Camera && !bNative)
    {
        Camera = SpawnBodyCamera(PC, Character);
        AresLog("[Camera] vue sur le corps: %s", Camera ? "ok" : "ECHEC");
    }
    if (!bFell) // le corps tombe quand la vue le quitte
    {
        bFell = true;
        OwnBody.Character = Character;
        OwnBody.Index = Character->Index;
        if (Character->Mesh)
            PlayDeath(Character);
    }
    ACameraActor* OldCamera = nullptr;
    if (Mate != Watched)
    {
        OldCamera = MateCamera;
        MateCamera = Mate ? SpawnMateCamera(Mate) : nullptr;
        Watched = MateCamera ? Mate : nullptr;
        FirstPersonMate = Watched;
        ArmsAt = Watched ? Now + 1000 : 0;
        if (Mate)
            BombAt = 0;
    }
    AActor* Target = MateCamera ? (AActor*)MateCamera : Bomb ? Bomb : Camera ? Camera : bNative && !bParked ? (AActor*)Character : nullptr;
    if (!Target || (bWatching && PC->GetViewTarget() == Target))
        return;
    static int Lines = 0;
    if (Lines++ < 60)
        AresLog("[Camera] vue sur %s (avant: %s)", Target->GetName().c_str(), NameOf(PC->GetViewTarget()).c_str());
    if (!bWatching)
        bTickMode = PC->bTickViewTargetModeEnabled;
    PC->bTickViewTargetModeEnabled = false; // sinon le jeu revient sur le personnage
    ShowActor(PC, Target, Bomb && !OldCamera ? 0.6f : 0.f); // pas de fondu depuis une camera detruite
    ThirdPerson(Character) = Target != Character; // sur soi : camera de mort du jeu
    bWatching = true;
    BombAt = Bomb ? Now : 0;
    if (OldCamera)
        OldCamera->K2_DestroyActor();
}
static void ClientSelf()
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientSelfUnsafe))
    {
        bBroken = true;
        BlockedInputs = 0;
        AresLog("[Joueur] ERREUR : blocage des touches et camera de mort coupes");
    }
    DriveDoors();
}
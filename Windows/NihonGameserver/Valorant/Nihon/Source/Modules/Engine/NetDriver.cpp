#include <pch.h>
#include <Headers/Modules/Engine/NetDriver.h>
#include <unordered_map>
INIT_MODULE(NetDriver);

void AresLog(const char* Format, ...); // Launch.cpp

// ---------------------------------------------------------------------------
// Reception du flux du joueur (ServerReceiveNetworkStream).
//
// L'exe est un build client : la partie serveur qui lisait ce flux a ete retiree
// a la compilation, donc deplacements et entrees (saut, couteau, tir) etaient
// recus puis jetes. Le decodeur, lui, est toujours la : on le rappelle ici.
// Le serveur fait confiance a la position envoyee par le client (usage prive).
//
// Flux = 0x52, deplacements, puis 0xA3, [1 bit, evenements d'entree].
// ---------------------------------------------------------------------------
struct FStreamMove // copie compacte passee a 0x1CFC820
{
    uint8 Flags;
    uint8 Roll;
    uint8 MovementMode;
    uint8 Pad;
    FVector Acceleration; // 0x04
    uint32 TimeStamp;     // 0x10
    FVector Location;     // 0x14
    float Unknown20;
    uint16 Pitch; // 0x24
    uint16 Yaw;   // 0x26
    uint8 Unknown28[4];
    FVector Velocity; // 0x2C
};
static_assert(offsetof(FStreamMove, TimeStamp) == 0x10 && offsetof(FStreamMove, Pitch) == 0x24 && offsetof(FStreamMove, Velocity) == 0x2C);

static std::vector<FStreamMove> StreamMoves;
static std::unordered_map<void*, uint32> LastMoves; // personnage -> dernier deplacement recu

// Appelee par le decodeur pour chaque deplacement lu.
static void (*StoreStreamMoveOG)(void* Movement, FStreamMove* Move);
static void StoreStreamMove(void* Movement, FStreamMove* Move)
{
    StreamMoves.push_back(*Move);
}

// Lecteur de bits natif (FBitReader).
struct FStreamReader
{
    alignas(16) uint8 Data[0x100] = {};

    FStreamReader(const uint8* Src, int64 NumBits)
    {
        ((void* (*)(void*, const uint8*, int64))(ImageBase + 0x226F2B0))(Data, Src, NumBits);
    }
    ~FStreamReader()
    {
        if (void* Buffer = *(void**)(Data + 0x90))
            ((void (*)(void*))(ImageBase + 0x21BF010))(Buffer);
        ((void (*)(void*))(ImageBase + 0x226FC10))(Data);
    }
    int64 Num() const { return *(const int64*)(Data + 0xA0); }
    int64& Pos() { return *(int64*)(Data + 0xA8); }
    int64 Left() { return Num() - Pos(); }
    uint32 Bits(int64 Count)
    {
        uint32 Value = 0;
        if (Left() >= Count)
            (*(void (***)(void*, void*, int64))Data)[0x58 / 8](Data, &Value, Count);
        return Value;
    }
};

// Retour au depart. Le client decide de sa position : tant qu'il n'a pas obei, ses
// anciens deplacements ramenaient le joueur ou il etait. On les ignore et on relance.
struct FTeleport { FVector Location; FRotator Rotation; uint64 Start = 0; uint64 LastSend = 0; int Sends = 0; };
static std::unordered_map<AShooterCharacter*, FTeleport> Teleports;

void StartTeleport(AShooterPlayerController* PC, const FVector& Location, const FRotator& Rotation)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    FTeleport& Teleport = Teleports[Character];
    Teleport = FTeleport();
    Teleport.Location = Location;
    Teleport.Rotation = Rotation;
    Teleport.Start = GetTickCount64();
    Character->K2_SetActorLocationAndRotation(Location, Rotation, false, nullptr, true);
}

void TickTeleport(AShooterPlayerController* PC)
{
    auto It = Teleports.find(PC->CachedShooterCharacter);
    if (It == Teleports.end())
        return;
    FTeleport& Teleport = It->second;
    const uint64 Now = GetTickCount64();
    if (Now - Teleport.Start > 5000)
    {
        Teleports.erase(It);
        return;
    }
    if (Now - Teleport.LastSend < 500)
        return;
    Teleport.LastSend = Now;
    ++Teleport.Sends;
    PC->ClientSetLocation(Teleport.Location, Teleport.Rotation);
}

static bool IsStaleMove(AShooterCharacter* Character, const FVector& Loc)
{
    auto It = Teleports.find(Character);
    if (It == Teleports.end())
        return false;
    const FVector& Target = It->second.Location;
    const float Limit = GetTickCount64() - It->second.Start < 500 ? 120.f : 600.f; // retour tout pres : l'ancienne position n'en est pas une preuve
    if (fabsf(Loc.X - Target.X) + fabsf(Loc.Y - Target.Y) + fabsf(Loc.Z - Target.Z) > Limit)
        return true;
    Teleports.erase(It);
    return false;
}

static void ApplyStreamMove(AShooterCharacter* Character, const FStreamMove& Move, uint32 PreviousTime)
{
    UCharacterMovementComponent* Movement = Character->CharacterMovement;
    const FVector& Loc = Move.Location;
    if (!(fabsf(Loc.X) < 1e6f && fabsf(Loc.Y) < 1e6f && fabsf(Loc.Z) < 1e6f)) // NaN compris
        return;
    if (IsStaleMove(Character, Loc))
        return;

    // Certains paquets n'ont pas la vitesse (zero) : on la deduit du deplacement.
    FVector Velocity = Move.Velocity;
    const float Delta = (Move.TimeStamp - PreviousTime) * *(float*)(ImageBase + 0x4AAD948);
    if (Velocity.X == 0 && Velocity.Y == 0 && Velocity.Z == 0 && PreviousTime && Delta > 0)
    {
        const FVector Old = Character->K2_GetActorLocation();
        const FVector Speed((Loc.X - Old.X) / Delta, (Loc.Y - Old.Y) / Delta, (Loc.Z - Old.Z) / Delta);
        if (fabsf(Speed.X) < 3000 && fabsf(Speed.Y) < 3000 && fabsf(Speed.Z) < 3000) // au-dela : teleportation
            Velocity = Speed;
    }

    FRotator View{};
    View.Pitch = Move.Pitch * (360.f / 65536.f);
    View.Yaw = Move.Yaw * (360.f / 65536.f);
    if (Character->Controller)
        Character->Controller->SetControlRotation(View);

    FRotator Body{};
    Body.Yaw = View.Yaw;
    Character->K2_SetActorLocationAndRotation(Loc, Body, false, nullptr, true);

    // Meme codage que le moteur : 0-7 = mode standard (+8 = NavWalking), 16+ = mode du jeu.
    const EMovementMode Mode = Move.MovementMode < 16 ? (EMovementMode)(Move.MovementMode & 7) : EMovementMode::MOVE_Custom;
    const uint8 CustomMode = Move.MovementMode < 16 ? 0 : Move.MovementMode - 16;
    if (Movement->MovementMode != Mode || Movement->CustomMovementMode != CustomMode)
        Movement->SetMovementMode(Mode, CustomMode);

    Movement->Velocity = Velocity;
    Character->RemoteViewPitch = Move.Pitch; // regard vu par les autres joueurs
}

// Accroupi et marche lente, envoyes aux autres joueurs. Memes bits que dans le jeu (0x1D09620).
static void ShareStance(AShooterCharacter* Character, uint8 Flags)
{
    Character->bCrouchHeld = (Flags >> 1) & 1;
    Character->bAlternateMovementHeld = (Flags >> 4) & 1;
}

// Les entrees attendent que l'horloge de deplacement du serveur atteigne leur date.
static uint32* GetServerMoveTime(UCharacterMovementComponent* Movement)
{
    const __int64 Data = ((__int64 (*)(void*))(ImageBase + 0x1CF3A80))(Movement);
    return Data ? (uint32*)(Data + *(int*)(*(__int64*)(Data + 0x10) + 4) + 0x18) : nullptr;
}

// Dash et updraft : la capacite attend que sa poussee (ForceModule) expire. Le jeu
// les fait avancer en simulant le deplacement, ce que le serveur ne fait pas : il
// restait bloque dans la capacite et y ramenait le client en boucle. La force
// calculee est ignoree, la position vient deja du client.
static void TickForceModules(AShooterCharacter* Character, float DeltaTime)
{
    UForceModuleManagerComponent* Manager = Character->ForceModuleManager;
    if (!Manager || Manager->ForceModules.Num() <= 0 || DeltaTime <= 0)
        return;

    static std::unordered_map<void*, uint64> Starts; // poussees en cours
    const int32 Before = Manager->ForceModules.Num();
    uint64& Start = Starts[Manager];
    if (!Start)
    {
        Start = GetTickCount64();
        UForceModule* Module = Manager->ForceModules[0];
        AresLog("[Poussee] debut: %s duree=%.2f", Module ? Module->GetName().c_str() : "None", Module ? Module->Duration : 0.f);
    }

    FVector Force{};
    ((FVector* (*)(UForceModuleManagerComponent*, FVector*, float))(ImageBase + 0x19D67A0))(Manager, &Force, DeltaTime);

    const int32 After = Manager->ForceModules.Num();
    if (After < Before)
        AresLog("[Poussee] fin apres %llu ms, restantes=%d, arme=%s", GetTickCount64() - Start, After,
                Character->Inventory && Character->Inventory->CurrentEquippable ? Character->Inventory->CurrentEquippable->GetName().c_str() : "None");
    if (After <= 0)
        Start = 0;
}

void ReceiveNetworkStream(UObject* Object, const void* Params)
{
    struct FStream { const uint8* Data; int32 Num; int32 Max; uint8 UnusedBits; };
    const FStream& Stream = *(const FStream*)Params;

    AShooterCharacter* Character = Object->Cast<AShooterCharacter>();
    if (!Character || !Character->InputStateComponent || !Character->CharacterMovement || !Stream.Data || Stream.Num <= 0 || Stream.UnusedBits > 7)
        return;

    static int Streams = 0, Moves = 0, Errors = 0;
    static uint64 LastLog = 0;
    ++Streams;

    UCharacterMovementComponent* Movement = Character->CharacterMovement;
    const __int64 Input = __int64(Character->InputStateComponent);
    FStreamReader Reader(Stream.Data, int64(Stream.Num) * 8 - Stream.UnusedBits);

    // 1) Deplacements
    StreamMoves.clear();
    const uint32 MoveMarker = Reader.Bits(8);
    uint8 MoveResult = 2;
    if (MoveMarker == 0x52)
        MoveResult = ((uint8 (*)(void*, void*, void*))(ImageBase + 0x1CE3C80))(Movement, Reader.Data, Movement);

    const std::vector<FStreamMove> NewMoves = std::move(StreamMoves);
    StreamMoves.clear();

    // 2) Evenements d'entree : ajoutes a la file traitee plus bas par TickInput.
    const __int64 Queue = Input + 0x248;
    int32 FirstEvent = -1;
    uint8 InputResult = 0;
    uint32 InputMarker = 0;
    if (MoveResult != 2)
    {
        InputMarker = Reader.Bits(8);
        if (InputMarker != 0xA3)
            InputResult = 2;
        else if (Reader.Left() > 32 && Reader.Bits(1))
        {
            // Le client a abandonne tout ce qui precede son premier evenement.
            const int64 Pos = Reader.Pos();
            FirstEvent = (int32)Reader.Bits(32);
            Reader.Pos() = Pos;
            ((void (*)(__int64, int32))(ImageBase + 0x1961A30))(Queue, FirstEvent - 1);

            void* Driver = ((void* (*)(AActor*))(ImageBase + 0x32423C0))(Character);
            InputResult = ((uint8 (*)(__int64, void*, void*, void*))(ImageBase + 0x19768F0))(Queue, Reader.Data, Driver, nullptr);
        }
    }

    // 3) Le jeu fait avancer entrees, inventaire et arme une fois par deplacement
    // simule, mais jamais pour un joueur distant dans ce build : on le fait ici.
    static auto TickInput = (void (*)(AShooterCharacter*, float DeltaTime))(ImageBase + 0x1D045A0);
    const float TimeUnit = *(float*)(ImageBase + 0x4AAD948); // 1/128 s
    uint32& LastMove = LastMoves[Character];
    const FStreamMove* Newest = nullptr;
    for (const FStreamMove& Move : NewMoves)
    {
        if (Move.TimeStamp <= LastMove)
            continue;

        const uint32 PreviousMove = LastMove;
        LastMove = Move.TimeStamp;
        Newest = &Move;
        ++Moves;

        ApplyStreamMove(Character, Move, PreviousMove);
        if (uint32* Time = GetServerMoveTime(Movement))
            *Time = max(*Time, Move.TimeStamp);
        const float DeltaTime = PreviousMove ? min((Move.TimeStamp - PreviousMove) * TimeUnit, 0.25f) : TimeUnit;
        TickForceModules(Character, DeltaTime);
        TickInput(Character, DeltaTime);
    }
    if (Newest)
        ShareStance(Character, Newest->Flags);

    const bool bError = MoveResult == 2 || InputResult == 2;
    Errors += bError;

    if (bError && Errors <= 5)
    {
        AresLog("[Nihon][Net] Stream decode error #%d (markers=%02X/%02X, bytes=%d)", Errors, MoveMarker, InputMarker, Stream.Num);
    }
}

// Accuse reception des entrees et des deplacements du client. Dans ce build
// ClientAckGoodMove est vide : tout passe par ClientAckInputAndMovement. Sans
// lui, les files d'entrees et de mouvements du client debordent.
static void AckInputAndMovement(AShooterCharacter* Character)
{
    if (!Character->InputStateComponent)
        return;

    struct FAckState { int32 EventID = -1; uint32 Move = 0; uint64 Time = 0; };
    static std::unordered_map<void*, FAckState> States;
    FAckState& State = States[Character];

    // Dernier evenement traite par le serveur (-1 = aucun) et dernier deplacement recu.
    const int32 EventID = *(int32*)(__int64(Character->InputStateComponent) + 0xA4C);
    const uint32 Move = LastMoves[Character];

    const uint64 Now = GetTickCount64();
    if ((EventID == State.EventID && Move == State.Move) || Now - State.Time < 30) // RPC fiable : on limite le debit
        return;

    if (State.EventID < 0 && EventID >= 0)
        AresLog("[Nihon][Net] Client input synced (event=%d)", EventID);

    State.EventID = EventID;
    State.Move = Move;
    State.Time = Now;

    FTimeStampIndex Stamp{};
    Stamp.Value = Move;
    Character->ClientAckInputAndMovement(EventID, Stamp);
}
// Envoie la correction d'inventaire initiale. Le client ignore toutes ses
// actions tant qu'il ne l'a pas traitee. La fonction native attend elle-meme que
// l'arme soit repliquee (etat PendingEquippableReplication), d'ou l'appel repete.
static void SyncInventory(AShooterCharacter* Character)
{
    static auto AuthIssueCorrection = (void (*)(UAresInventory*, bool bForce))(ImageBase + 0x1999D20);

    UAresInventory* Inventory = Character->Inventory;
    if (!Inventory || !Inventory->CurrentEquippable)
        return;

    if (!Inventory->bInitialServerCorrectionSent || Inventory->AuthCorrectionState == EServerCorrectionState::PendingEquippableReplication)
        AuthIssueCorrection(Inventory, false);

    static std::unordered_map<void*, int> LastStates; // par joueur
    int& LastState = LastStates.try_emplace(Character, -1).first->second;
    const int State = Inventory->bInitialServerCorrectionSent ? (int)Inventory->AuthCorrectionState : 100 + (int)Inventory->AuthCorrectionState;
    if (LastState != State)
    {
        LastState = State;
        AresLog("[Nihon][Net] Inventory synced (state=%d, equippable=%s)", (int)Inventory->AuthCorrectionState, Inventory->CurrentEquippable->GetName().c_str());
    }
}

void TickMatchFlow(); // MatchFlow.cpp

void (*TickFlushOG)(UNetDriver* _this, float DeltaTime);
void NetDriver::TickFlush(UNetDriver* _this, float DeltaTime)
{
    if (_this->World && _this == _this->World->NetDriver)
        TickMatchFlow();
    ServerReplicateActors(_this, DeltaTime);

    for (UNetConnection* Connection : _this->ClientConnections)
    {
        if (!Connection || !Connection->PlayerController)
            continue;
        AShooterPlayerController* PC = Connection->PlayerController->Cast<AShooterPlayerController>();
        if (!PC)
            continue;
        static bool bFirst = false;
        if (!bFirst)
            continue;

        if (bFirst)
        {
            printf("[Runtime] PlayerController: %s\n", PC->GetName().c_str());
            printf("[Runtime] CachedShooterCharacter: %s\n", PC->CachedShooterCharacter ? PC->CachedShooterCharacter->GetName().c_str() : "None");
            bFirst = false;
        }
        _this->World->AuthorityGameMode->HandleStartingNewPlayer(PC);
        FTransform Trans = UKismetMathLibrary::MakeTransform(FVector(0, 0, 1200), FRotator(), FVector(1));
        AShooterCharacter* Pawn = (AShooterCharacter*)SpawnActor(_this->World->AuthorityGameMode->GetDefaultPawnClassForController(PC), Trans, PC,
                                                                 ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn); //_this->SpawnDefaultPawnAtTransform(PC, Trans);
                                                                                                                                      //       PC->Possess(Pawn);
        PC->CachedShooterCharacter = Pawn->Cast<AShooterCharacter>();
        PC->Pawn = Pawn;
        PC->CachedShooterCharacter->SetOwner(PC);
        _this->World->AuthorityGameMode->InitializeHUDForPlayer(PC);
        PC->AuthPossessSpawnedCharacter();
    }

    return TickFlushOG(_this, DeltaTime);
}

int32 NetDriver::ServerReplicateActors(UNetDriver* _this, float DeltaSeconds)
{
    if (_this->ClientConnections.Num() == 0 || !_this->World)
    {
        return 0;
    }

    // ReplicationFrame : le moteur ne recompare les proprietes d'un objet que si ce
    // numero a change. (0x30C, incremente avant, n'est qu'un compteur de RPC : les
    // armes etaient envoyees une fois puis plus jamais mises a jour.)
    ++*(int32*)(__int64(_this) + 0x38);

    const int32 NumClientsToTick = ServerReplicateActors_PrepConnections(_this, DeltaSeconds);
    
	if (NumClientsToTick == 0)
    {
        // No connections are ready this frame
        return 0;
    }

  //  static float (*GetMaxTickRate)(UGameEngine*, float DeltaSeconds) = decltype(GetMaxTickRate)(ImageBase + 0xF8C334);
   // static void (*SendClientAdjustment)(APlayerController*) = decltype(SendClientAdjustment)(ImageBase + 0x9FA03E0);

    float ServerTickTime =120.f;// GetMaxTickRate(UGameEngine::GetEngine(), DeltaSeconds);
    ServerTickTime = 1.f / ServerTickTime;

    std::vector<AActor*> ConsiderList;
    ServerReplicateActors_BuildConsiderList(_this, ConsiderList, ServerTickTime);
    for (int32 i = 0; i < _this->ClientConnections.Num(); i++)
    {
        UNetConnection* Connection = _this->ClientConnections[i];
        if (Connection)
        {
            if (Connection->ViewTarget)
            {
                if (Connection->PlayerController)
                {
                    // Accuse reception des deplacements, sinon la file du client deborde.
                    static auto SendClientAdjustment = (void (*)(APlayerController*))(ImageBase + 0x3828E80);
                    APlayerController* PC = Connection->PlayerController;
                    static std::unordered_map<void*, int> LastAcks; // par joueur
                    int& LastAck = LastAcks.try_emplace(PC, -1).first->second;
                    const int Ack = PC->Pawn && PC->AcknowledgedPawn == PC->Pawn;
                    if (LastAck != Ack)
                    {
                        LastAck = Ack;
                        AresLog("[Server] pawn=%s confirme par le client: %s", PC->Pawn ? PC->Pawn->GetName().c_str() : "None", Ack ? "oui" : "non");
                    }
                    AShooterCharacter* Character = Ack ? PC->Pawn->Cast<AShooterCharacter>() : nullptr;
                    if (Character)
                    {
                        SyncInventory(Character);
                        AckInputAndMovement(Character); // avant : SendClientAdjustment remet l'attente a zero
                    }
                    SendClientAdjustment(PC);
                    int Count = ServerReplicateActors_ProcessActors(_this, Connection, ConsiderList);
               //     printf("[Runtime] replicated %d actors to client %d\n", Count, i);
                }
            }
        }
    }

    return int32();
}

int32 NetDriver::ServerReplicateActors_ProcessActors(UNetDriver* _this, UNetConnection* Connection, std::vector<AActor*>& Actors)
{
    static void (*CallPreReplication)(AActor* Actor, UNetDriver* Driver) = decltype(CallPreReplication)(ImageBase + 0x3230F70);
    static bool (*DemoReplicateActor)(UNetDriver*, AActor*, UNetConnection*, bool) = decltype(DemoReplicateActor)(ImageBase + 0x3489090);

    int FinalActors = 0;

    if (Connection)
    {
        for (auto& Actor : Actors)
        {
            if (Actor && Connection)
            {
                if (!Actor)
                    continue;

                if (Actor->IsA(APlayerController::StaticClass()) && Connection->PlayerController && Actor != Connection->PlayerController)
                    continue;

                CallPreReplication(Actor, _this);
                // Regard haut/bas d'un joueur : le jeu ne l'envoie pas, on le glisse dans la rotation.
                if (Actor->IsA(AShooterCharacter::StaticClass()))
                {
                    AShooterCharacter* Character = (AShooterCharacter*)Actor;
                    if (Character->Controller && Character->Controller->IsA(APlayerController::StaticClass()))
                        Character->ReplicatedMovement.Rotation.Pitch = Character->RemoteViewPitch * (360.f / 65536.f);
                }
                DemoReplicateActor(_this, Actor, Connection, false);
                FinalActors++;
            }
        }
    }

    return FinalActors;
}

int32 NetDriver::ServerReplicateActors_PrepConnections(UNetDriver* _this, float DeltaSeconds)
{
    int32 NumClientsToTick = _this->ClientConnections.Num();

    bool bFoundReadyConnection = false;

    for (int32 ConnIdx = 0; ConnIdx < _this->ClientConnections.Num(); ConnIdx++)
    {
        UNetConnection* Connection = _this->ClientConnections[ConnIdx];
        if (!Connection)
            continue;
        // Handle not ready channels.
        //@note: we cannot add Connection->IsNetReady(0) here to check for saturation, as if that's the case we still want to figure out the list of relevant actors
        //			to reset their NetUpdateTime so that they will get sent as soon as the connection is no longer saturated
        AActor* OwningActor = Connection->OwningActor;
        if (OwningActor != NULL)
        {
            bFoundReadyConnection = true;

            // the view target is what the player controller is looking at OR the owning actor itself when using beacons
            AActor* DesiredViewTarget = OwningActor;
            if (Connection->PlayerController)
            {
                if (AActor* ViewTarget = Connection->PlayerController->GetViewTarget())
                {
                    DesiredViewTarget = ViewTarget;
                }
            }
            Connection->ViewTarget = DesiredViewTarget;

            for (int32 ChildIdx = 0; ChildIdx < Connection->Children.Num(); ChildIdx++)
            {
                UNetConnection* Child = Connection->Children[ChildIdx];
                APlayerController* ChildPlayerController = Child->PlayerController;
                AActor* DesiredChildViewTarget = Child->OwningActor;

                if (ChildPlayerController)
                {
                    AActor* ChildViewTarget = ChildPlayerController->GetViewTarget();

                    if (ChildViewTarget)
                    {
                        DesiredChildViewTarget = ChildViewTarget;
                    }
                }

                Child->ViewTarget = DesiredChildViewTarget;
            }
        }
        else
        {
            Connection->ViewTarget = NULL;
            for (int32 ChildIdx = 0; ChildIdx < Connection->Children.Num(); ChildIdx++)
            {
                Connection->Children[ChildIdx]->ViewTarget = NULL;
            }
        }
    }

    return bFoundReadyConnection ? NumClientsToTick : 0;
}

ULevel* GetLevel(AActor* Actor)
{
    auto Outer = Actor->Outer;

    while (Outer)
    {
        if (Outer->Class == ULevel::StaticClass())
            return (ULevel*)Outer;
        else
            Outer = Outer->Outer;
    }
    return nullptr;
}

static FNetworkObjectList& GetNetworkObjectList(UNetDriver* Driver)
{
    return *(*(class TSharedPtr<FNetworkObjectList>*)(__int64(Driver) + 0x758));
}


void NetDriver::ServerReplicateActors_BuildConsiderList(UNetDriver* _this, std::vector<AActor*>& OutConsiderList, const float ServerTickTime)
{
    static void (*CallPreReplication)(AActor* Actor, UNetDriver* Driver) = decltype(CallPreReplication)(ImageBase + 0x3230F70);

    for (const TSharedPtr<FNetworkObjectInfo>& ObjectInfo : GetNetworkObjectList(_this).ActiveNetworkObjects)
    {
        FNetworkObjectInfo* ActorInfo = ObjectInfo.Get();
        if (!ActorInfo)
            continue;

        AActor* Actor = ActorInfo->Actor;
        if (!Actor || Actor->NetDriverName != _this->NetDriverName)
            continue;

        auto Outer = Actor->Outer;
        if (Actor->RemoteRole == ENetRole::ROLE_None || (Actor->NetDormancy == ENetDormancy::DORM_Initial))
            continue;

        ULevel* Level = GetLevel(Actor);
        if (!Level || Level == Level->OwningWorld->CurrentLevelPendingVisibility || Level == Level->OwningWorld->CurrentLevelPendingInvisibility)
            continue;

        ActorInfo->bPendingNetUpdate = true;

        OutConsiderList.push_back(Actor);
        CallPreReplication(Actor, _this);
    }
}

// Le GS tournait a 30 images/s (reglage reseau du moteur, plus la limite "jeu en arriere-plan"),
// donc 30 positions par seconde : tout paraissait sacade chez les joueurs.
static float (*MaxTickRateOG)(void* Engine, float DeltaTime, bool bSmoothing);
static float MaxTickRate(void* Engine, float DeltaTime, bool bSmoothing)
{
    UWorld* World = UWorld::GetWorld();
    return World && World->NetDriver ? 64.f : MaxTickRateOG(Engine, DeltaTime, bSmoothing);
}

void NetDriver::Init()
{
    Hooking::Hook(ImageBase + 0x1934B40, MaxTickRate, MaxTickRateOG);
    AresLog("[Nihon][Net] Tick rate: %s", MaxTickRateOG ? "64 Hz" : "FAILED");
    Hooking::Hook(ImageBase + 0x3704C10, TickFlush, TickFlushOG);
    Hooking::Hook(ImageBase + 0x1CFC820, StoreStreamMove, StoreStreamMoveOG);
}


// Client : armes lancees, inclus par Abilities.inl. Le serveur envoie leur position pendant le
// vol ; on la suit en douceur, et on joue le bruit du lancer.
struct FThrownView
{
    FKept Item;
    FVector Last;
    uint64 Seen = 0, MovedAt = 0;
    bool bMoving = false, bTold = false;
    FKept Speaker;
};
static std::vector<FThrownView> ThrownViews;

// Sans porteur, le modele reste detache : il flotte a cote de l'arme. On le raccroche.
static void HangModel(AAresEquippable* Item)
{
    USkeletalMeshComponent* Mesh = Item->Mesh3P;
    USceneComponent* Root = Item->K2_GetRootComponent();
    if (!Root || Root == Mesh)
        return;
    AAresEquippable* Model = Item->Class->DefaultObject ? Item->Class->DefaultObject->Cast<AAresEquippable>() : nullptr;
    const USkeletalMeshComponent* From = Model ? Model->Mesh3P : nullptr;
    Mesh->K2_AttachToComponent(Root, FName(), EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, false);
    Mesh->K2_SetRelativeLocationAndRotation(From ? From->RelativeLocation : FVector(0.f, 0.f, 0.f), From ? From->RelativeRotation : FRotator(0.f, 0.f, 0.f), false, nullptr, true);
}

// Rendre un modele visible montre aussi ce qui y est accroche, dont la zone de ramassage (une forme
// en fil de fer). On recache ces formes ; les collisions ne changent pas.
static void HideShapesUnder(USceneComponent* Part, int Depth, int& Hidden)
{
    if (!Part || Depth > 6)
        return;
    if (Part->IsA(UShapeComponent::StaticClass()) && !Part->bHiddenInGame)
    {
        Part->SetHiddenInGame(true, false);
        ++Hidden;
    }
    for (int i = 0; i < Part->AttachChildren.Num(); i++)
        HideShapesUnder(Part->AttachChildren[i], Depth + 1, Hidden);
}

static void HideShapes(AActor* Item)
{
    int Hidden = 0;
    HideShapesUnder(Item->K2_GetRootComponent(), 0, Hidden);
    for (UActorComponent* Component : Item->GetComponentsByClass(UShapeComponent::StaticClass()))
        HideShapesUnder((USceneComponent*)Component, 6, Hidden);
    static int Lines = 0;
    if (Hidden && Lines++ < 30)
        AresLog("[Sol] %s: %d formes de ramassage recachees", Item->GetName().c_str(), Hidden);
}

static void ClientThrownUnsafe()
{
    static uint64 NextScan = 0;
    static double LastClock = 0.0;
    const uint64 Now = GetTickCount64();
    const double Clock = ScanClock();
    const float DeltaTime = (float)min(0.1, (Clock - LastClock) / 1000.0);
    LastClock = Clock;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState)
        return;
    auto IsLoose = [](AAresEquippable* Item) { return !Item->Owner && !Item->MyPawn && !Item->bActorIsBeingDestroyed && Item->Mesh3P; };
    if (Now >= NextScan)
    {
        NextScan = Now + 30;
        for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
        {
            const bool bKind = Item->EquippableSlot == EAresItemSlot::Primary || Item->EquippableSlot == EAresItemSlot::Secondary || Item->EquippableSlot == EAresItemSlot::Level;
            if (!bKind || !IsLoose(Item) || Item->GetName().find("Default__") == 0)
                continue;
            bool bKnown = false;
            for (const FThrownView& View : ThrownViews)
                bKnown |= View.Item.Object == Item && View.Item.Index == Item->Index;
            if (bKnown)
                continue;
            FThrownView Fresh;
            Fresh.Item = FKept(Item);
            Fresh.Last = Item->ReplicatedMovement.Location;
            Fresh.Seen = Now;
            ThrownViews.push_back(Fresh);
        }
    }
    for (size_t i = 0; i < ThrownViews.size();)
    {
        FThrownView& View = ThrownViews[i];
        AAresEquippable* Item = (AAresEquippable*)View.Item.Actor();
        if (!Item || !IsLoose(Item))
        {
            ThrownViews.erase(ThrownViews.begin() + i);
            continue;
        }
        ++i;
        const FRepMovement& Move = Item->ReplicatedMovement;
        const FVector To(Move.Location.X, Move.Location.Y, Move.Location.Z);
        if (Distance3D(To, View.Last) > 0.5f)
        {
            const bool bStart = !View.bMoving && (View.Last.X != 0.f || View.Last.Y != 0.f || Now - View.Seen < 400);
            View.Last = To;
            View.MovedAt = Now;
            if (bStart)
            {
                View.bMoving = true;
                USkeletalMeshComponent* Mesh = Item->Mesh3P;
                Mesh->SetSimulatePhysics(false);
                Item->SetActorEnableCollision(false);
                Item->SetActorHiddenInGame(false);
                Mesh->SetHiddenInGame(false, true);
                Mesh->SetVisibility(true, true);
                HideShapes(Item);
                if (Item->Mesh1P)
                    Item->Mesh1P->SetHiddenInGame(true, true);
                Item->K2_SetActorLocation(To, false, nullptr, true);
                HangModel(Item);
                PlayRobotSound(View.Speaker, Item, "Play_GunDrop_Throw_Generic_Temp");
                AresLog("[Sol] vol suivi: %s depuis (%.0f %.0f %.0f)", Item->GetName().c_str(), To.X, To.Y, To.Z);
            }
        }
        if (!View.bMoving || Now - View.MovedAt > 1500) // posee : on n'y touche plus
        {
            if (View.bMoving && !View.bTold)
            {
                View.bTold = true;
                const FVector At = Item->K2_GetActorLocation(), Mesh = Item->Mesh3P->K2_GetComponentLocation();
                AresLog("[Sol] vol fini: %s en (%.0f %.0f %.0f), modele (%.0f %.0f %.0f)", Item->GetName().c_str(), At.X, At.Y, At.Z, Mesh.X, Mesh.Y, Mesh.Z);
            }
            continue;
        }
        const FVector At = Item->K2_GetActorLocation();
        const FRotator Facing = Item->K2_GetActorRotation();
        const float Part = Distance3D(At, To) > 500.f ? 1.f : 1.f - expf(-25.f * DeltaTime);
        auto Blend = [Part](float From, float Goal) {
            const float Turn = fmodf(Goal - From, 360.f);
            return From + (Turn > 180.f ? Turn - 360.f : Turn < -180.f ? Turn + 360.f : Turn) * Part;
        };
        const FVector Next(At.X + (To.X - At.X) * Part, At.Y + (To.Y - At.Y) * Part, At.Z + (To.Z - At.Z) * Part);
        Item->K2_SetActorLocationAndRotation(Next, FRotator(Blend(Facing.Pitch, Move.Rotation.Pitch), Blend(Facing.Yaw, Move.Rotation.Yaw), Blend(Facing.Roll, Move.Rotation.Roll)), false, nullptr, true);
        if (Distance3D(Item->Mesh3P->K2_GetComponentLocation(), Next) > 30.f)
        {
            Item->Mesh3P->SetSimulatePhysics(false);
            HangModel(Item);
        }
    }
}

// Releve des mouvements du joueur : une ligne par direction tenue, pour voir ce que recoivent les
// animations des bras (premiere personne) et du corps.
static void TellStride(const char* Part, USkeletalMeshComponent* Mesh, const char* Way)
{
    UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
    if (!Anim || !Anim->IsA(UShooterCharacterAnimInstance::StaticClass()))
    {
        AresLog("[Pas] %s %s: animations=%s", Way, Part, NameOf(Anim).c_str());
        return;
    }
    UShooterCharacterAnimInstance* Mine = (UShooterCharacterAnimInstance*)Anim;
    const FAnimationStateParams& P = Mine->AnimationStateParams;
    AresLog("[Pas] %s %s: vitesse (%.0f %.0f) allure %.0f acceleration (%.0f %.0f) etat=%d penche=%.2f/%.2f/%.2f elan=%.2f/%.2f additif=%.2f immobile=%d corps=%.0f", Way, Part, P.Velocity.X, P.Velocity.Y, P.CurrentSpeed2D, P.Acceleration.X, P.Acceleration.Y, (int)P.MovementState,
        P.AnimLeanPitchAndRollStrength, P.AnimLeanYawStrength, P.AnimLeanTranslationStrength, P.YawMomentumRotation, P.PitchMomentumRotation, P.MovementAdditiveAlpha, (int)P.bStandingStill, P.UpperBodyYawLookSpace);
    AresLog("[Pas] %s %s: course bras=%s, jambes=%s, haut=%s, composant=%d", Way, Part, NameOf(Mine->Run1PSlotArray.PrimaryAnimSequence).c_str(), NameOf(Mine->RunLowerBody3PSlotArray.PrimaryBlendspace).c_str(), NameOf(Mine->RunUpperBody3PSlotArray.PrimaryBlendspace).c_str(), (int)Mine->HasAnimationStateComponent);
}

// Debut de manche : le compteur affiche doit suivre le chargeur rempli par le serveur.
static void FollowAmmo(AShooterCharacter* Character)
{
    static uint64 Next = 0;
    static std::unordered_map<UObject*, int> Late;
    if (GetTickCount64() < Next || !Character->Inventory)
        return;
    Next = GetTickCount64() + 300;
    if (((AShooterGameState*)UWorld::GetWorld()->GameState)->Phase != EAresGamePhase::RoundStarting)
    {
        Late.clear();
        return;
    }
    for (UItemSlot* Slot : Character->Inventory->ItemSlots)
    {
        AAresEquippable* Weapon = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
        if (!Weapon || (Weapon->EquippableSlot != EAresItemSlot::Primary && Weapon->EquippableSlot != EAresItemSlot::Secondary))
            continue;
        for (UActorComponent* Component : Weapon->GetComponentsByClass(UAmmoComponent::StaticClass()))
        {
            UAmmoComponent* Ammo = (UAmmoComponent*)Component;
            const int32 Before = Ammo->PredictedResourceAmount;
            Late[Ammo] = Before < Ammo->AuthResourceAmount ? Late[Ammo] + 1 : 0;
            if (Late[Ammo] != 3) // laisse au jeu le temps de le faire
                continue;
            Ammo->OnRep_AuthResourceAmount();
            const int32 Native = Ammo->PredictedResourceAmount;
            if (Native < Ammo->AuthResourceAmount)
            {
                Ammo->PredictedResourceAmount = Ammo->AuthResourceAmount;
                Ammo->NotifyResourceChanged();
            }
            AresLog("[Munitions] compteur en retard, %s %s: %d -> %d (jeu: %d)", Weapon->GetName().c_str(), Ammo->GetName().c_str(), Before, Ammo->PredictedResourceAmount, Native);
        }
    }
}

static void ClientStrideUnsafe()
{
    static uint64 Next = 0, Since = 0;
    static int Held = -1, Told[4] = {};
    const uint64 Now = GetTickCount64();
    if (Now < Next)
        return;
    Next = Now + 50;
    UWorld* World = UWorld::GetWorld();
    APlayerController* Local = World && World->GameState ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterCharacter* Character = Local && Local->Pawn ? Local->Pawn->Cast<AShooterCharacter>() : nullptr;
    if (!Character || Character->bActorIsBeingDestroyed || !Character->CharacterMovement)
        return;
    FollowAmmo(Character);
    const FVector Speed = Character->CharacterMovement->Velocity;
    const float Yaw = Local->ControlRotation.Yaw * 0.0174533f;
    const float Ahead = Speed.X * cosf(Yaw) + Speed.Y * sinf(Yaw), Across = Speed.Y * cosf(Yaw) - Speed.X * sinf(Yaw);
    static const char* const Ways[4] = { "avant", "arriere", "droite", "gauche" };
    const int Way = Ahead > 300.f && fabsf(Across) < 100.f ? 0 : Ahead < -300.f && fabsf(Across) < 100.f ? 1 : Across > 300.f && fabsf(Ahead) < 100.f ? 2 : Across < -300.f && fabsf(Ahead) < 100.f ? 3 : -1;
    if (Way != Held)
    {
        Held = Way;
        Since = Now;
        return;
    }
    if (Way < 0 || Now < Since + 350 || Told[Way] >= 3)
        return;
    ++Told[Way];
    Since = Now + 2000; // pas deux releves d'affilee
    TellStride("bras", Character->GetMesh1P(), Ways[Way]);
    TellStride("corps", Character->Mesh, Ways[Way]);
}

static void ClientStride()
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientStrideUnsafe))
    {
        bBroken = true;
        AresLog("[Pas] ERREUR : releve coupe");
    }
}

static void ClientThrown() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientThrownUnsafe))
    {
        bBroken = true;
        AresLog("[Sol] ERREUR : suivi des armes lancees coupe");
    }
}
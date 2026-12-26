#include <pch.h>
#include <Headers/Modules/ShooterGame/AresInventory.h>
#include <unordered_map>
#include <algorithm>
#include <functional>
#include <limits>

// ---------------------------------------------------------------------------
// Deroulement d'une partie : phases de manche, boutique et sorts.
//
// La machine a etats du mode de jeu est complete dans l'exe, mais le code serveur
// qui annoncait la phase a chaque changement d'etat est vide (0x12928B0). Le jeu
// restait donc sur l'etat de chargement : barrieres levees, boutique fermee.
// ---------------------------------------------------------------------------
void AresLog(const char* Format, ...); // Launch.cpp
void FillAmmo(AAresEquippable* Weapon); // ShooterGameMode.cpp
void RefillAmmo(AAresEquippable* Weapon);


static std::string NameOf(UObject* Object) { return Object ? Object->GetName() : "None"; }

// ---------------------------------------------------------------------------
// Recherches d'objets (Shared.hpp) et mesure des saccades.
// ---------------------------------------------------------------------------
double ScanClock()
{
    static LARGE_INTEGER Frequency{};
    if (!Frequency.QuadPart)
        QueryPerformanceFrequency(&Frequency);
    LARGE_INTEGER Now;
    QueryPerformanceCounter(&Now);
    return Now.QuadPart * 1000.0 / Frequency.QuadPart;
}

struct FScanCost { int Count = 0; double Total = 0.0; };
static std::unordered_map<UClass*, FScanCost> ScanCosts;
void ReportScan(UClass* Class, double Start)
{
    FScanCost& Cost = ScanCosts[Class];
    ++Cost.Count;
    Cost.Total += ScanClock() - Start;
}

bool ListActors(UClass* Class, std::vector<UObject*>& Out)
{
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->GameState || !Class)
        return false;
    static UFunction* Function = UGameplayStatics::StaticClass()->FindFunction("GetAllActorsOfClass");
    if (!Function)
        return false;
    // Meme tableau a chaque appel : le jeu reutilise sa memoire au lieu d'en perdre.
    static struct { UObject* Context; UClass* Class; struct { UObject** Data; int32 Num, Max; } Actors; } Parms{};
    Parms.Context = World;
    Parms.Class = Class;
    Parms.Actors.Num = 0;
    UGameplayStatics::StaticClass()->DefaultObject->ProcessEvent(Function, &Parms);
    for (int32 i = 0; i < Parms.Actors.Num; i++)
        if (UObject* Actor = Parms.Actors.Data[i])
            Out.push_back(Actor);
    return true;
}

// Toutes les 10 s : images, plus longue image, temps pris par la DLL.
static void TickPerf(double Start)
{
    static double Since = 0.0, LastFrame = 0.0, Longest = 0.0, Mine = 0.0, Worst = 0.0;
    static int Frames = 0, Slow = 0, Lines = 0;
    const double Now = ScanClock();
    if (LastFrame > 0.0)
    {
        Longest = max(Longest, Start - LastFrame);
        Slow += Start - LastFrame > 25.0;
    }
    LastFrame = Start;
    ++Frames;
    Mine += Now - Start;
    Worst = max(Worst, Now - Start);
    if (Since == 0.0)
        Since = Now;
    if (Now - Since < 10000.0)
        return;
    std::string Text;
    for (auto& Pair : ScanCosts)
        if (Pair.second.Total > 5.0)
            Text += " " + NameOf(Pair.first) + "=" + std::to_string(Pair.second.Count) + "x/" + std::to_string((int)Pair.second.Total) + "ms";
    if (Lines++ < 400)
        AresLog("[Perf] %d images en %.0f s, la plus longue %.0f ms, %d au-dela de 25 ms | DLL: %.0f ms, pire %.1f ms | recherches:%s", Frames, (Now - Since) / 1000.0, Longest, Slow, Mine, Worst, Text.empty() ? " aucune" : Text.c_str());
    ScanCosts.clear();
    Since = Now;
    Longest = Mine = Worst = 0.0;
    Frames = Slow = 0;
}

static AShooterGameMode* GetGameMode()
{
    UWorld* World = UWorld::GetWorld();
    return World && World->AuthorityGameMode ? World->AuthorityGameMode->Cast<AShooterGameMode>() : nullptr;
}

static AShooterGameState* GetGameState()
{
    AShooterGameMode* GameMode = GetGameMode();
    return GameMode && GameMode->GameState ? GameMode->GameState->Cast<AShooterGameState>() : nullptr;
}

static UBaseGameStateComponent* GetRoundState()
{
    AShooterGameMode* GameMode = GetGameMode();
    if (!GameMode || !GameMode->StateMachine)
        return nullptr;
    UObject* State = ((UObject * (*)(void*))(ImageBase + 0x18D7290))(GameMode->StateMachine);
    return State ? State->Cast<UBaseGameStateComponent>() : nullptr;
}

// Drone de Sova, camera de Cypher : le joueur conduit un autre personnage, mais c'est son corps qui compte.
static bool IsDrone(UObject* Pawn)
{
    static std::unordered_map<UClass*, bool> Known;
    if (!Pawn || !Pawn->Class)
        return false;
    auto It = Known.find(Pawn->Class);
    if (It != Known.end())
        return It->second;
    const std::string Name = Pawn->Class->GetName();
    return Known[Pawn->Class] = Name.find("Pawn_Hunter_E") == 0 || Name.find("Pawn_Gumshoe_Q") == 0;
}

static std::vector<AShooterPlayerController*> GetPlayers()
{
    std::vector<AShooterPlayerController*> Players;
    UWorld* World = UWorld::GetWorld();
    if (!World || !World->NetDriver)
        return Players;
    for (UNetConnection* Connection : World->NetDriver->ClientConnections)
    {
        if (!Connection || !Connection->PlayerController)
            continue;
        AShooterPlayerController* PC = Connection->PlayerController->Cast<AShooterPlayerController>();
        if (PC && IsDrone(PC->Pawn))
        {
            AShooterPlayerState* State = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
            AShooterCharacter* Body = State ? State->SpawnedCharacterState.SpawnedCharacter : nullptr;
            if (!Body || Body->bActorIsBeingDestroyed || IsDrone(Body))
                continue;
            PC->CachedShooterCharacter = Body;
            Players.push_back(PC);
            continue;
        }
        if (PC && PC->Pawn && PC->AcknowledgedPawn == PC->Pawn && PC->CachedShooterCharacter)
            Players.push_back(PC);
    }
    return Players;
}

// ---------------------------------------------------------------------------
// Joueur : fiche privee (exigee par la boutique du client), argent, charges.
// ---------------------------------------------------------------------------
static const char* RoleName(EAresTeamRole Role) { return Role == EAresTeamRole::Attacker ? "attaque" : Role == EAresTeamRole::Defender ? "defense" : "aucun"; }

static UBombTeamComponent* GetPlayerTeam(AShooterPlayerController* PC)
{
    AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    return PlayerState && PlayerState->TeamComponent ? PlayerState->TeamComponent->Cast<UBombTeamComponent>() : nullptr;
}

static FAresTeamInfo* FindTeam(AShooterGameState* GameState, EAresTeamRole Role)
{
    for (FAresTeamInfo& Info : GameState->TeamComponents)
        if (Info.Team && Info.TeamRole == Role)
            return &Info;
    return nullptr;
}

// Inscrit les deux equipes si le jeu ne l'a pas fait : rouge attaque, bleu defend.
static void RegisterTeams(AShooterGameState* GameState)
{
    static bool bDone = false;
    if (bDone)
        return;
    bDone = true;

    AresLog("[Equipe] deja inscrites: %d", GameState->TeamComponents.Num());
    for (UBombTeamComponent* Team : GetObjectsOfClass<UBombTeamComponent>())
    {
        if (Team->Outer != GameState)
            continue;
        bool bKnown = false;
        int Count = 0;
        for (FAresTeamInfo& Info : GameState->TeamComponents)
        {
            bKnown |= Info.Team == Team;
            ++Count;
        }
        if (Team->Team == EAresTeam::AresTeam_Invalid && Count < 2)
            Team->Team = Count == 0 ? EAresTeam::AresTeam_Red : EAresTeam::AresTeam_Blue;
        if (!bKnown && Count < 2)
        {
            FAresTeamInfo Info{};
            Info.Team = Team;
            Info.TeamRole = Team->Team == EAresTeam::AresTeam_Red ? EAresTeamRole::Attacker : EAresTeamRole::Defender;
            GameState->TeamComponents.Add(Info);
        }
        AresLog("[Equipe] %s: equipe=%d %s", Team->GetName().c_str(), (int)Team->Team, bKnown ? "connue" : "ajoutee");
    }
    for (FAresTeamInfo& Info : GameState->TeamComponents)
        AresLog("[Equipe]   %s role=%s", NameOf(Info.Team).c_str(), RoleName(Info.TeamRole));
}

static EAresTeamRole GetPlayerRole(AShooterGameState* GameState, AShooterPlayerController* PC)
{
    if (UBombTeamComponent* Mine = GetPlayerTeam(PC))
        for (FAresTeamInfo& Info : GameState->TeamComponents)
            if (UBombTeamComponent* Team = Info.Team ? Info.Team->Cast<UBombTeamComponent>() : nullptr)
                if (Team->Team == Mine->Team)
                    return Info.TeamRole;
    return EAresTeamRole::Attacker;
}

// Tous les joueurs connectes, meme si leur personnage n'est pas encore confirme.
static std::vector<AShooterPlayerController*> ConnectedPlayers()
{
    std::vector<AShooterPlayerController*> Players;
    UWorld* World = UWorld::GetWorld();
    if (World && World->NetDriver)
        for (UNetConnection* Connection : World->NetDriver->ClientConnections)
            if (AShooterPlayerController* PC = Connection && Connection->PlayerController ? Connection->PlayerController->Cast<AShooterPlayerController>() : nullptr)
                Players.push_back(PC);
    return Players;
}

static void AssignTeam(AShooterPlayerController* PC)
{
    AShooterGameState* GameState = GetGameState();
    if (!GameState)
        return;
    RegisterTeams(GameState);

    UBombTeamComponent* Mine = GetPlayerTeam(PC);
    if (!Mine)
    {
        AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
        AresLog("[Equipe] joueur sans composant d'equipe utilisable: %s", PlayerState && PlayerState->TeamComponent ? NameOf(PlayerState->TeamComponent->Class).c_str() : "None");
        return;
    }


    // Tous les joueurs ensemble contre les bots : le premier attaque, les suivants prennent
    // son equipe, dans le camp ou elle se trouve a ce moment-la.
    EAresTeamRole Role = EAresTeamRole::Attacker;
    for (AShooterPlayerController* Other : ConnectedPlayers())
    {
        UBombTeamComponent* Theirs = Other != PC && Other->CachedShooterCharacter ? GetPlayerTeam(Other) : nullptr;
        if (!Theirs || Theirs->Team == EAresTeam::AresTeam_Invalid)
            continue;
        Role = GetPlayerRole(GameState, Other);
        break;
    }
    FAresTeamInfo* Info = FindTeam(GameState, Role);
    UBombTeamComponent* Side = Info ? Info->Team->Cast<UBombTeamComponent>() : nullptr;
    Mine->Team = Side ? Side->Team : Role == EAresTeamRole::Attacker ? EAresTeam::AresTeam_Red : EAresTeam::AresTeam_Blue;
    Mine->SetIsReplicated(true);
    Mine->OnRep_TeamChanged();
    AresLog("[Equipe] joueur: equipe=%d (%s) role=%s", (int)Mine->Team, Mine->GetTeamName().ToString().c_str(), RoleName(GetPlayerRole(GameState, PC)));
}

void CreatePlayerInfo(AShooterPlayerController* PC)
{
    AssignTeam(PC);

    AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    if (!PlayerState || PlayerState->PlayerInfo)
        return;

    auto* Info = SpawnActorUnfinished<AOwnerExclusivePlayerInfo>(AOwnerExclusivePlayerInfo::StaticClass(), FVector(), FRotator(), PC);
    if (!Info)
    {
        AresLog("[Joueur] fiche privee: creation ECHOUEE");
        return;
    }
    Info->AresController = PC;
    PlayerState->PlayerInfo = Info;
    FinishSpawnActor(Info, FVector(), FRotator());
    if (Info->RemoteRole == ENetRole::ROLE_None)
        Info->SetReplicates(true);
    AresLog("[Joueur] fiche privee creee: %s achats=%s role distant=%d", NameOf(Info).c_str(), NameOf(Info->PlayerPurchaseablesComponent).c_str(), (int)Info->RemoteRole);
}

bool Nihon_IsInfiniteCredits();
bool Nihon_IsInfiniteAbilities();

static void SetMoney(AShooterPlayerController* PC, int32 Amount)
{
    AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    if (!PlayerState || !PlayerState->MoneyManagementComponent)
        return;
    PlayerState->MoneyManagementComponent->Money = Amount;
}

static int32 GetMoney(AShooterPlayerController* PC)
{
    AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    return PlayerState && PlayerState->MoneyManagementComponent ? PlayerState->MoneyManagementComponent->Money : 0;
}

static bool OwnsItem(AShooterCharacter* Character, UObject* Item)
{
    for (UItemSlot* Slot : Character->Inventory->ItemSlots)
        if (Slot && Slot->Contents == Item)
            return true;
    return false;
}

static void SetCharges(UResourceComponent* Resource, int32 Amount)
{
    ((void (*)(UResourceComponent*, int32))(ImageBase + 0x18CDC90))(Resource, Amount);
    Resource->AuthResourceAmount = Resource->PredictedResourceAmount;
}

static bool AbilitiesAreFree(); // Economy.inl

void FillAbilities(AShooterPlayerController* PC)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (!Character || !Character->Inventory)
        return;

    for (UActorComponent* Component : GetObjectsOfClass<UActorComponent>())
    {
        UObject* Owner = Component->Outer;
        if (!Owner || !OwnsItem(Character, Owner))
            continue;

        if (UAbilityRechargeComponent* Recharge = Component->Cast<UAbilityRechargeComponent>())
        {
            if (Recharge->CurrentCharges < Recharge->MaxCharges)
                Recharge->CurrentCharges = Recharge->MaxCharges;
            continue;
        }
        UResourceComponent* Resource = Component->Cast<UResourceComponent>();
        if (!Resource || Resource->IsA(UAmmoComponent::StaticClass()) || Resource->IsA(UExternalResourceComponent::StaticClass()))
            continue;

        int32 Wanted = 1;
        if (UEquipmentChargeComponent* Charge = Resource->Cast<UEquipmentChargeComponent>())
            Wanted = max(1, Charge->MaxCharges);
        if (USignatureAbilityResourceComponent* Signature = Resource->Cast<USignatureAbilityResourceComponent>())
            Signature->AuthSignatureChargeAmount = 0;

        const int32 Before = Resource->AuthResourceAmount;
        if (Before < Wanted)
            SetCharges(Resource, Wanted);
    }

    if (AShooterPlayerState* PlayerState = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr)
        if (AbilitiesAreFree()) // sinon l'ultime se gagne, voir Economy.inl
            PlayerState->NumUltimatePoints = max(PlayerState->NumUltimatePoints, 10);
}

// ---------------------------------------------------------------------------
// Boutique
// ---------------------------------------------------------------------------
static std::unordered_map<UObject*, int32> BoughtThisRound; // objet -> prix paye

struct FReplacedItem
{
    AShooterPlayerController* PC;
    AShooterCharacter* Character;
    AAresItem* Old;
    AAresEquippable* New;
    uint64 Time;
    int Step;
};
static std::vector<FReplacedItem> Replaced;

static void SetStoreOpen(AShooterGameState* GameState, bool bOpen)
{
    if (GameState->GameInfo.bIsStoreEnabled == bOpen && GameState->bIsShoppingEnabled == bOpen)
        return;
    GameState->GameInfo.bIsStoreEnabled = bOpen;
    GameState->bIsShoppingEnabled = bOpen;
    if (AShooterGameMode* GameMode = GetGameMode())
        GameMode->OnBuyPhaseUpdated.Process(bOpen);
    AresLog("[Boutique] %s", bOpen ? "ouverte" : "fermee");
}

static UAresPurchasableEquippable* FindPurchasable(AShooterGameState* GameState, UClass* ItemClass)
{
    if (UAresStore* Store = GameState->GetAresStore())
    {
        FPurchasableList List = Store->GetPurchasables();
        for (UAresPurchasable* Entry : List.Purchasables)
            if (UAresPurchasableEquippable* Item = Entry ? Entry->Cast<UAresPurchasableEquippable>() : nullptr)
                if ((UClass*)Item->EquippableClass == ItemClass)
                    return Item;
    }
    for (UAresPurchasableEquippable* Item : GetObjectsOfClass<UAresPurchasableEquippable>())
        if ((UClass*)Item->EquippableClass == ItemClass)
            return Item;
    return nullptr;
}

static uint8 SlotForClass(UClass* ItemClass, EAresItemSlot Asked)
{
    if (AAresItem* Default = ItemClass->DefaultObject ? ItemClass->DefaultObject->Cast<AAresItem>() : nullptr)
        return (uint8)Default->EquippableSlot;
    return (uint8)Asked;
}

// Bouclier : la fiche achetee ne protege pas a elle seule, il faut remplir la section
// "bouclier" du personnage, que le jeu replique ensuite au client.
static UDamageSectionComponent* GetShieldSection(AShooterCharacter* Character)
{
    for (UDamageSectionComponent* Section : GetObjectsOfClass<UDamageSectionComponent>())
        if (Section->Outer == Character && Section->Type == EDamageSectionType::Shield)
            return Section;
    return nullptr;
}

static float ShieldForPrice(int32 Price) { return Price > 400 ? 50.f : 25.f; } // lourd 1000, leger 400

static void SetShield(AShooterCharacter* Character, float Amount)
{
    UDamageSectionComponent* Section = GetShieldSection(Character);
    if (!Section)
    {
        AresLog("[Bouclier] aucune section bouclier sur %s", Character->GetName().c_str());
        return;
    }
    const float Before = Section->Life, BeforeMax = Section->MaximumLife;
    Section->AuthSetMaximumLife(Amount);
    Section->AuthSetLife(Amount);
    const bool bNative = Section->Life == Amount && Section->MaximumLife == Amount;
    if (!bNative)
    {
        Section->MaximumLife = Amount;
        Section->Life = Amount;
        Section->OnRep_MaximumLife();
        Section->OnRep_Life();
    }
    Section->bAlive = Amount > 0.f;
    Character->ForceNetUpdate();
    AresLog("[Bouclier] %s: %.0f/%.0f -> %.0f/%.0f (%s), replique=%d, lu par le jeu=%.0f", Character->GetName().c_str(), Before, BeforeMax, Section->Life, Section->MaximumLife, bNative ? "natif" : "force", (int)Section->bReplicates, Character->GetShield());
}

static int32 TakeRefund(UObject* Item)
{
    auto It = BoughtThisRound.find(Item);
    if (It == BoughtThisRound.end())
        return 0;
    const int32 Price = It->second;
    BoughtThisRound.erase(It);
    return Price;
}

static int32 AbilityPrice(AShooterGameState* GameState, UClass* ItemClass, UEquipmentChargeComponent* Charge); // Economy.inl
static bool SellAbility(AShooterGameState* GameState, AShooterPlayerController* PC, AAresItem* Item);         // Economy.inl

// Sort deja en poche : l'achat ajoute une charge. Rend faux si ce n'est pas un sort.
static bool BuyCharge(AShooterGameState* GameState, AShooterPlayerController* PC, UClass* ItemClass)
{
    AAresItem* Item = nullptr;
    for (UItemSlot* Slot : PC->CachedShooterCharacter->Inventory->ItemSlots)
        if (Slot && Slot->Contents && Slot->Contents->Class == ItemClass)
            Item = Slot->Contents;
    if (!Item)
        return false;
    for (UEquipmentChargeComponent* Charge : GetObjectsOfClass<UEquipmentChargeComponent>())
    {
        if (Charge->Outer != Item)
            continue;
        const int32 Price = AbilityPrice(GameState, ItemClass, Charge), Money = GetMoney(PC);
        const bool bAllowed = Charge->AuthResourceAmount < max(1, Charge->MaxCharges) && Price <= Money;
        if (bAllowed)
        {
            SetCharges(Charge, Charge->AuthResourceAmount + 1);
            ++Charge->ChargesBoughtThisRound;
            SetMoney(PC, Money - Price);
        }
        AresLog("[Boutique] charge %s %s: prix=%d charges=%d argent=%d", ItemClass->GetName().c_str(), bAllowed ? "achetee" : "refusee", Price, Charge->AuthResourceAmount, GetMoney(PC));
        return true;
    }
    return false;
}

static void HandlePurchase(AShooterPlayerController* PC, UClass* ItemClass, EAresItemSlot AskedSlot)
{
    AShooterGameState* GameState = GetGameState();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (!GameState || !Character || !Character->Inventory || !ItemClass)
        return;

    const std::string Name = ItemClass->GetName();
    if (!GameState->GameInfo.bIsStoreEnabled)
    {
        AresLog("[Boutique] achat %s refuse: boutique fermee", Name.c_str());
        return;
    }
    UAresPurchasableEquippable* Purchasable = FindPurchasable(GameState, ItemClass);
    if (!Purchasable && BuyCharge(GameState, PC, ItemClass))
        return;
    if (!Purchasable)
    {
        AresLog("[Boutique] achat %s refuse: article inconnu", Name.c_str());
        return;
    }

    UAresInventory* Inventory = Character->Inventory;
    const uint8 Slot = SlotForClass(ItemClass, AskedSlot);
    if (Slot >= (uint8)EAresItemSlot::Count || !Inventory->ItemSlots[Slot])
    {
        AresLog("[Boutique] achat %s refuse: emplacement %d invalide", Name.c_str(), Slot);
        return;
    }

    const int32 Money = GetMoney(PC);
    const int32 Price = Purchasable->Cost;
    AAresItem* Old = Inventory->ItemSlots[Slot]->Contents;

    // Meme objet deja possede : charge de sort en plus, sinon rien a acheter.
    if (Old && Old->Class == ItemClass)
    {
        if (Slot == (uint8)EAresItemSlot::Armor && Price <= Money && Character->GetShield() < ShieldForPrice(Price)) // abime
        {
            SetMoney(PC, Money - Price);
            SetShield(Character, ShieldForPrice(Price));
            return;
        }
        if (BuyCharge(GameState, PC, ItemClass))
            return;
        AresLog("[Boutique] achat %s refuse: deja possede", Name.c_str());
        return;
    }

    auto OldPrice = BoughtThisRound.find(Old);
    const int32 Refund = OldPrice == BoughtThisRound.end() ? 0 : OldPrice->second;
    if (Price > Money + Refund)
    {
        AresLog("[Boutique] achat %s refuse: prix=%d argent=%d", Name.c_str(), Price, Money);
        return;
    }

    AAresItem* Item = nullptr;
    if (ItemClass->DefaultObject->IsA(AAresEquippable::StaticClass()))
    {
        TSubclassOf<AAresEquippable> EquippableClass = ItemClass;
        Item = Inventory->AuthCreateAndAddEquippable(EquippableClass);
    }
    else
    {
        TSubclassOf<AAresItem> AsItem = ItemClass;
        Item = AresInventory::AuthCreateAndAddItem(Inventory, AsItem, EInventoryTransaction::Purchase, (EAresItemSlot)Slot);
    }
    if (!Item)
    {
        AresLog("[Boutique] achat %s: creation ECHOUEE", Name.c_str());
        return;
    }

    AAresEquippable* Weapon = Item->Cast<AAresEquippable>();
    if (Weapon)
    {
        Weapon->MyPawn = Character;
        Weapon->AttributeOwner = Character;
        FillAmmo(Weapon);
    }
    if (Slot == (uint8)EAresItemSlot::Armor)
    {
        Item->MyPawn = Character;
        SetShield(Character, ShieldForPrice(Price));
    }
    TakeRefund(Old);
    BoughtThisRound[Item] = Price;
    SetMoney(PC, Nihon_IsInfiniteCredits() ? 9000 : (Money + Refund - Price));
    Replaced.push_back({ PC, Character, Old, Weapon, GetTickCount64(), 0 });
    AresLog("[Boutique] achat %s: emplacement=%d prix=%d argent=%d remplace=%s", Name.c_str(), Slot, Price, GetMoney(PC), NameOf(Old).c_str());
}

UClass* GetSidearmClass(); // ShooterGameMode.cpp

static void HandleSell(AShooterPlayerController* PC, UClass* ItemClass, EAresItemSlot AskedSlot)
{
    AShooterGameState* GameState = GetGameState();
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    if (!GameState || !GameState->GameInfo.bIsStoreEnabled || !Character || !Character->Inventory || !ItemClass)
        return;

    UAresInventory* Inventory = Character->Inventory;
    const uint8 Slot = SlotForClass(ItemClass, AskedSlot);
    AAresItem* Item = Slot < (uint8)EAresItemSlot::Count && Inventory->ItemSlots[Slot] ? Inventory->ItemSlots[Slot]->Contents : nullptr;
    if (Item && Item->Class == ItemClass && SellAbility(GameState, PC, Item))
        return;
    if (!Item || Item->Class != ItemClass || BoughtThisRound.find(Item) == BoughtThisRound.end())
    {
        AresLog("[Boutique] vente %s refusee: pas achete cette manche", NameOf(ItemClass).c_str());
        return;
    }

    SetMoney(PC, GetMoney(PC) + TakeRefund(Item));
    if (Slot == (uint8)EAresItemSlot::Armor)
        SetShield(Character, 0.f);
    Inventory->ItemSlots[Slot]->Contents = nullptr;
    Inventory->ItemSlots[Slot]->OnRep_Contents();
    Inventory->OnRep_ItemSlots();
    Character->OnInventoryItemsChanged();

    UItemSlot* MeleeSlot = Inventory->ItemSlots[(uint8)EAresItemSlot::Melee];
    AAresEquippable* Melee = MeleeSlot && MeleeSlot->Contents ? MeleeSlot->Contents->Cast<AAresEquippable>() : nullptr;
    Replaced.push_back({ PC, Character, Item, Melee, GetTickCount64(), 0 });
    AresLog("[Boutique] vente %s: argent=%d", NameOf(ItemClass).c_str(), GetMoney(PC));

    // Un pistolet revendu rend le Classic, gratuit.
    if (Slot == (uint8)EAresItemSlot::Secondary && GetSidearmClass() && ItemClass != GetSidearmClass())
        HandlePurchase(PC, GetSidearmClass(), EAresItemSlot::Secondary);
}

// Appelee par le crochet ProcessEvent pour ServerPurchase / ServerSell.
struct FPurchaseParams
{
    UClass* Item;
    EAresItemSlot Slot;
    EAresPurchasableType Type;
};
void ReceivePurchase(UObject* Object, const void* Params, bool bSell)
{
    AShooterPlayerController* PC = Object->Cast<AShooterPlayerController>();
    const FPurchaseParams* Purchase = (const FPurchaseParams*)Params;
    if (!PC || !Purchase)
        return;
    AresLog("[Boutique] demande de %s: %s emplacement=%d type=%d", bSell ? "vente" : "achat", NameOf(Purchase->Item).c_str(), (int)Purchase->Slot, (int)Purchase->Type);
    if (bSell)
        HandleSell(PC, Purchase->Item, Purchase->Slot);
    else
        HandlePurchase(PC, Purchase->Item, Purchase->Slot);
}

// L'ancien objet n'est detruit qu'une fois le nouveau connu du client et en main.
static void TickReplacedItems()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < Replaced.size();)
    {
        FReplacedItem& Entry = Replaced[i];
        const uint64 Age = Now - Entry.Time;
        UAresInventory* Inventory = Entry.PC->CachedShooterCharacter == Entry.Character ? Entry.Character->Inventory : nullptr;
        bool bDone = !Inventory;

        if (!bDone && Entry.Step == 0 && Age > 400)
        {
            Entry.Step = 1;
            if (Entry.New)
                Inventory->ClientOnEquippableAdded(Entry.New);
            if (Entry.New && Entry.Old && Inventory->CurrentEquippable == Entry.Old)
            {
                Inventory->SetDesiredEquippable(Entry.New, EEquipSpeed::Fast, EEquipSource::GrantEquippable);
                Entry.Step = 2;
            }
        }
        else if (!bDone && Entry.Step == 2 && Age > 1200)
        {
            Entry.Step = 1;
            ((void (*)(UAresInventory*, bool))(ImageBase + 0x1999D20))(Inventory, true); // realigne le client
        }
        else if (!bDone && Entry.Step == 1 && Age > 3000)
        {
            const bool bInUse = Entry.Old && (Inventory->CurrentEquippable == Entry.Old || Inventory->DesiredEquippable == Entry.Old);
            if (Entry.Old && !bInUse)
                Entry.Old->K2_DestroyActor();
            bDone = !bInUse || Age > 60000;
        }

        if (bDone)
            Replaced.erase(Replaced.begin() + i);
        else
            ++i;
    }
}

// ---------------------------------------------------------------------------
// Manches
// ---------------------------------------------------------------------------
static UObject* TrackedState = nullptr; // etat courant et heure d'entree
static uint64 TrackedSince = 0;

static const char* PhaseName(EAresGamePhase Phase)
{
    static const char* Names[] = { "attente", "debut de partie", "achat", "manche", "fin de manche", "changement de camp", "fin de partie" };
    return (uint8)Phase < 7 ? Names[(uint8)Phase] : "?";
}

// Murs de debut de manche : leur animation se joue, mais ils restent en place.
static void SetBarriers(bool bUp)
{
    int Count = 0;
    std::vector<AActor*> Walls;
    for (AActor* Actor : GetObjectsOfClass<AActor, true>())
    {
        if (!Actor->Class || Actor->Class->GetName().find("SpawnBarrier") == std::string::npos || Actor->GetName().find("Default__") == 0)
            continue;
        Actor->SetActorHiddenInGame(!bUp);
        Actor->SetActorEnableCollision(bUp);
        Walls.push_back(Actor);
        ++Count;
    }
    if (bUp) // rembobine la dissolution, sinon le mur reviendrait invisible
        for (UTimelineComponent* Timeline : GetObjectsOfClass<UTimelineComponent>())
            if (std::find(Walls.begin(), Walls.end(), (AActor*)Timeline->Outer) != Walls.end())
            {
                Timeline->Stop();
                Timeline->SetPlaybackPosition(0.f, false, true);
            }
    AresLog("[Manche] murs %s: %d", bUp ? "remis" : "retires", Count);
}

// Le code serveur qui renvoyait les joueurs au depart est vide : on les ramene la ou
// ils sont apparus la premiere fois.
void StartTeleport(AShooterPlayerController* PC, const FVector& Location, const FRotator& Rotation); // NetDriver.cpp
void TickTeleport(AShooterPlayerController* PC);                                                    // NetDriver.cpp

struct FSpawnPoint { FVector Location; FRotator Rotation; };
static std::unordered_map<AShooterPlayerController*, FSpawnPoint> SpawnPoints;

void RememberSpawn(AShooterPlayerController* PC, const FVector& Location, float Yaw) // ShooterGameMode.cpp
{
    FRotator Rotation{};
    Rotation.Yaw = Yaw;
    SpawnPoints[PC] = { Location, Rotation };
    AresLog("[Depart] point retenu: (%.0f %.0f %.0f) angle=%.0f", Location.X, Location.Y, Location.Z, Yaw);
}

// Le jeu prenait un point de depart au hasard, tous camps confondus.
AActor* PickStart(AShooterPlayerController* PC, AActor* Default) // ShooterGameMode.cpp
{
    AShooterGameState* GameState = GetGameState();
    if (!GameState)
        return Default;
    const EAresTeamRole Role = GetPlayerRole(GameState, PC);
    const std::vector<AShooterPlayerController*> Connected = ConnectedPlayers(); // un joueur parti ne garde pas sa place

    std::vector<AShooterTeamStart*> Good, Enabled;
    int Total = 0, Attack = 0, Defense = 0;
    for (AShooterTeamStart* Start : GetObjectsOfClass<AShooterTeamStart, true>())
    {
        if (Start->GetName().find("Default__") == 0 || Start->bActorIsBeingDestroyed)
            continue;
        ++Total;
        const EAresTeamRole StartRole = Start->RoleComponent ? Start->RoleComponent->TeamRole : EAresTeamRole::None;
        Attack += StartRole == EAresTeamRole::Attacker;
        Defense += StartRole == EAresTeamRole::Defender;
        const FVector At = Start->K2_GetActorLocation();
        bool bTaken = false;
        for (auto& Pair : SpawnPoints)
            bTaken |= Pair.first != PC && std::find(Connected.begin(), Connected.end(), Pair.first) != Connected.end() && fabsf(Pair.second.Location.X - At.X) + fabsf(Pair.second.Location.Y - At.Y) < 120.f;
        if (StartRole != Role || bTaken)
            continue;
        Good.push_back(Start);
        if (!Start->bDisabledSpawn)
            Enabled.push_back(Start);
    }
    const std::vector<AShooterTeamStart*>& List = Enabled.empty() ? Good : Enabled;
    AresLog("[Depart] %d points (attaque=%d defense=%d), role=%s: %d possibles", Total, Attack, Defense, RoleName(Role), (int)List.size());
    return List.empty() ? Default : List[GetTickCount64() % List.size()];
}

static void SendToSpawn(AShooterPlayerController* PC)
{
    auto It = SpawnPoints.find(PC);
    if (It == SpawnPoints.end())
    {
        AresLog("[Depart] aucun point retenu pour ce joueur");
        return;
    }
    StartTeleport(PC, It->second.Location, It->second.Rotation);
}
static bool IsSpike(AAresEquippable* Item);
static void ClearDropped();
static void ResetAbilities(); // Abilities.inl

// Armes au sol et ancien spike : retires avant que le jeu ne cree ceux de la manche.
static void ClearGround()
{
    int Count = 0;
    for (AAresOnGroundEquippable* Ground : GetObjectsOfClass<AAresOnGroundEquippable>())
    {
        if (Ground->GetName().find("Default__") == 0 || Ground->bActorIsBeingDestroyed)
            continue;
        AAresEquippable* Weapon = Ground->MyEquippable;
        bool bOwned = Weapon && Weapon->Owner && Weapon->Owner->IsA(AShooterCharacter::StaticClass());
        for (AShooterPlayerController* PC : GetPlayers())
            bOwned |= Weapon && OwnsItem(PC->CachedShooterCharacter, Weapon);
        if (bOwned) // ramassee : elle appartient a un joueur
            continue;
        Ground->K2_DestroyActor();
        if (Weapon && !Weapon->bActorIsBeingDestroyed)
            Weapon->K2_DestroyActor();
        ++Count;
    }
    ClearDropped();
    // Le jeu cree un nouveau spike a chaque manche : l'ancien, porte ou non, disparait.
    for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
    {
        if (!IsSpike(Item))
            continue;
        bool bHeld = false;
        for (AShooterPlayerController* PC : GetPlayers())
        {
            AShooterCharacter* Character = PC->CachedShooterCharacter;
            UAresInventory* Inventory = Character->Inventory;
            if (!Inventory || !OwnsItem(Character, Item))
                continue;
            bHeld = true;
            for (UItemSlot* Slot : Inventory->ItemSlots)
            {
                if (!Slot || Slot->Contents != Item)
                    continue;
                Slot->Contents = nullptr;
                Slot->OnRep_Contents();
            }
            Inventory->OnRep_ItemSlots();
            Character->OnInventoryItemsChanged();
            UItemSlot* MeleeSlot = Inventory->ItemSlots[(uint8)EAresItemSlot::Melee];
            AAresEquippable* Melee = MeleeSlot && MeleeSlot->Contents ? MeleeSlot->Contents->Cast<AAresEquippable>() : nullptr;
            Replaced.push_back({ PC, Character, Item, Melee, GetTickCount64(), 0 });
        }
        if (!bHeld)
            Item->K2_DestroyActor();
        ++Count;
    }
    AresLog("[Manche] objets au sol retires: %d", Count);
}

static bool bBombPlanted = false;
static uint64 BombPlantedAt = 0;

static AAresCeremony* PickCeremony(AShooterGameMode* GameMode)
{
    UAresCeremonyComponent* Component = GameMode->CeremonyComponent;
    if (!Component)
        return nullptr;
    if (Component->RegisteredCeremonies.Num() == 0)
    {
        for (int i = 0; i < Component->PrioritySortedCeremonies.Num(); i++)
        {
            UClass* Class = Component->PrioritySortedCeremonies[i];
            AActor* Actor = Class ? SpawnActor(Class, FVector()) : nullptr;
            AAresCeremony* Ceremony = Actor ? Actor->Cast<AAresCeremony>() : nullptr;
            AresLog("[Ceremonie] %s: %s", NameOf(Class).c_str(), Ceremony ? "creee" : "ECHEC");
            if (!Ceremony)
                continue;
            Ceremony->bAlwaysRelevant = true; // objet cache : sinon jamais envoye au client
            Ceremony->SetReplicates(true);
            Component->RegisteredCeremonies.Add(Ceremony);
        }
    }
    // Triees par priorite : la derniere est la victoire ordinaire.
    AAresCeremony* Chosen = nullptr;
    for (AAresCeremony* Ceremony : Component->RegisteredCeremonies)
        if (Ceremony && (!Chosen || Chosen->Class->GetName().find("Default") == std::string::npos))
            Chosen = Ceremony;
    return Chosen;
}

static bool bDefused = false;
static uint64 DefusedAt = 0;

#include "Economy.inl"

static void CountBots(int* Alive, int* Total);
static void HealPlayers();
static void ScheduleBots();
static void ResetDoors(); // Extras.inl

static void DecideRound(AShooterGameMode* GameMode, AShooterGameState* GameState)
{
    EAresTeamRole Winner = EAresTeamRole::Defender; // temps ecoule sans spike
    EAresRoundOutcome Outcome = EAresRoundOutcome::TimeExpired;
    int Alive[2] = {}, Total[2] = {};
    for (AShooterPlayerController* PC : GetPlayers())
    {
        const int Side = GetPlayerRole(GameState, PC) == EAresTeamRole::Defender;
        ++Total[Side];
        Alive[Side] += PC->CachedShooterCharacter->GetHealth() > 0.f && !IsPlayerDead(PC);
    }
    CountBots(Alive, Total);
    if (bDefused)
        Outcome = EAresRoundOutcome::Defuse;
    else if (bBombPlanted && GetTickCount64() - BombPlantedAt > 43000)
    {
        Winner = EAresTeamRole::Attacker;
        Outcome = EAresRoundOutcome::Detonate;
    }
    else if (Total[1] && !Alive[1])
    {
        Winner = EAresTeamRole::Attacker;
        Outcome = EAresRoundOutcome::Elimination;
    }
    else if (Total[0] && !Alive[0])
        Outcome = EAresRoundOutcome::Elimination;
    else if (bBombPlanted)
        Outcome = EAresRoundOutcome::Defuse;

    FAresTeamInfo* Info = FindTeam(GameState, Winner);
    if (Info)
    {
        ++Info->Wins;
        ++Info->Points;
        GameState->WinnerOfLastRound = Info->Team;

        FAresRoundResult Result{};
        Result.WinningTeam = Info->Team->GetTeamName();
        Result.RoundResult = Outcome;
        // L'annonce du client lit le resultat a l'indice du numero de manche.
        while (GameState->RoundResults.Num() < GameState->RoundNumber)
            GameState->RoundResults.Add(Result);
        GameState->RoundResults.Add(Result);
        bMatchOver = Info->Wins >= kWinsNeeded;
        if (bMatchOver)
            AresLog("[Partie] terminee: victoire de l'equipe en %s", RoleName(Winner));
    }
    PayRound(GameState, Winner, bBombPlanted);
    AAresCeremony* Ceremony = PickCeremony(GameMode);
    GameState->ChosenCeremonyForRound = Ceremony;
    if (Info) // WinnerOfLastRound n'est pas replique : le client l'apprend par ce message
        for (AShooterPlayerController* PC : GetPlayers())
            PC->ClientOnWinningTeam(Info->Team);
    GameState->ForceNetUpdate();
    AresLog("[Manche] gagnant: %s, raison=%d, victoires=%d, ceremonie=%s", RoleName(Winner), (int)Outcome, Info ? Info->Wins : -1, NameOf(Ceremony).c_str());
}

static void ResetRound(AShooterGameState* GameState)
{
    bBombPlanted = bDefused = false;
    GameState->ChosenCeremonyForRound = nullptr; // pour que la meme ceremonie puisse rejouer
    static bool bFirst = true; // premiere manche : les joueurs viennent d'apparaitre
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        const float Max = (float)Character->GetMaxHealth();
        if (Max > 0.f && Character->GetHealth() < Max)
            Character->SetHealth(Max);
        if (!bFirst)
            SendToSpawn(PC);
    }
    bFirst = false;
    HealPlayers();
    ScheduleBots();
    ResetDoors();
    ResetAbilities();
}

static std::unordered_map<AShooterPlayerController*, bool> Equipped; // a deja recu credits et sorts
static bool bRoundOpened = false;

// Agent choisi apres le debut de la manche : les credits etaient deja distribues, il restait a 0,
// puis la manche suivante lui reprenait tout. On lui donne le depart normal des son arrivee.
static void WelcomeLatePlayers(AShooterGameState* GameState)
{
    static std::unordered_map<AShooterPlayerController*, uint64> Seen;
    if (!bRoundOpened)
        return;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (Equipped[PC] || !PC->PlayerState || !PC->CachedShooterCharacter || !PC->CachedShooterCharacter->Inventory)
            continue;
        uint64& At = Seen[PC];
        if (!At)
            At = GetTickCount64() + 500; // le temps que ses objets existent
        if (GetTickCount64() < At)
            continue;
        Equipped[PC] = true;
        SetMoney(PC, kStartMoney);
        StripLoadout(PC);
        RefreshAbilities(GameState, PC, true);
        AresLog("[Credits] joueur arrive en cours de manche %d: %d credits, role=%s", GameState->RoundNumber + 1, GetMoney(PC), RoleName(GetPlayerRole(GameState, PC)));
    }
}

static void BeginBuyPhase(AShooterGameState* GameState)
{
    bRoundOpened = true;
    std::vector<AShooterPlayerController*> Fallen; // avant ResetRound, qui les soigne
    for (AShooterPlayerController* PC : GetPlayers())
        if (IsPlayerDead(PC))
            Fallen.push_back(PC);
    bFreshLoadout = AdvanceMatch(GameState);
    if (bFreshLoadout)
    {
        LossStreak[0] = LossStreak[1] = 0;
        for (FBotWallet& Wallet : Wallets)
            Wallet = FBotWallet();
    }
    ResetRound(GameState);
    PickCeremony(GetGameMode()); // creees d'avance : le client doit les connaitre a la fin de la manche

    BoughtThisRound.clear();
    for (AShooterPlayerController* PC : GetPlayers())
    {
        const bool bFresh = bFreshLoadout || !Equipped[PC];
        const bool bWasFallen = std::find(Fallen.begin(), Fallen.end(), PC) != Fallen.end();
        Equipped[PC] = true;
        if (bFresh)
            SetMoney(PC, kStartMoney);

        if (bWasFallen)
        {
            // Properly respawn a fresh AShooterCharacter via UE4 RestartPlayer so the client
            // rebuilds its Alive HUD, abilities, melee 1P mesh, and lobby skins cleanly.
            AShooterCharacter* OldPawn = PC->CachedShooterCharacter;
            PC->UnPossess();
            PC->CachedShooterCharacter = nullptr;
            if (OldPawn && !OldPawn->bActorIsBeingDestroyed)
                OldPawn->K2_DestroyActor();
            if (AShooterGameMode* GM = GetGameMode())
                GM->RestartPlayer(PC);
            AresLog("[Nihon][Respawn] Respawned fallen player cleanly for round %d", GameState->RoundNumber + 1);
        }
        else if (bFresh)
        {
            StripLoadout(PC);
        }

        if (!PC->CachedShooterCharacter || !PC->CachedShooterCharacter->Inventory)
            continue;

        RefreshAbilities(GameState, PC, bFresh);
        if (bWasFallen)
            FillAbilities(PC);
        for (UItemSlot* Slot : PC->CachedShooterCharacter->Inventory->ItemSlots)
            if (AAresEquippable* Weapon = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr)
            {
                Weapon->MyPawn = PC->CachedShooterCharacter;
                Weapon->AttributeOwner = PC->CachedShooterCharacter;
                FillAmmo(Weapon);
                if (Weapon->EquippableSlot == EAresItemSlot::Primary || Weapon->EquippableSlot == EAresItemSlot::Secondary)
                    RefillAmmo(Weapon);
            }
        PC->CachedShooterCharacter->Inventory->OnRep_ItemSlots();
        PC->CachedShooterCharacter->OnInventoryItemsChanged();
        AShooterPlayerState* PlayerState = PC->PlayerState->Cast<AShooterPlayerState>();
        if (PlayerState)
        {
            PlayerState->SpawnedCharacterState.bIsAlive = true;
            PlayerState->SpawnedCharacterState.SpawnedCharacter = PC->CachedShooterCharacter;
            if (PlayerState->PlayerInfo)
                PlayerState->PlayerInfo->bLoadoutFinalized = false;
            PlayerState->ForceNetUpdate();
        }
    }
    AresLog("[Nihon][Round] Buy Phase started (Round %d)", GameState->RoundNumber + 1);
}

// Fin de manche : le resultat part par la replication, l'annonce par un appel direct
// qui la doublerait. On annonce donc un peu plus tard.
static uint64 AnnounceAt = 0;

static void AnnouncePhase(EAresGamePhase Phase)
{
    AShooterGameMode* GameMode = GetGameMode();
    AShooterGameState* GameState = GetGameState();
    AnnounceAt = 0;
    // Ne pas ecrire Phase soi-meme : MulticastSetPhase ignore une phase deja active.
    if (!GameMode || !GameState || GameState->Phase == Phase)
        return;
    GameState->MulticastSetPhase(Phase);
    GameMode->OnPhaseChange.Process(Phase);
}

// Le jeu ignore les sorts tant que la partie n'est pas "active" (0x1A18820). Le code
// serveur qui ecrivait les dates de debut et de fin est absent : -1 = pas de date,
// 0 = deja passee, donc effet immediat des deux cotes.
static void SetGameplayActive(AShooterGameState* GameState, bool bActive)
{
    FAresGameInfo& Info = GameState->GameInfo;
    Info.AuthGameplayStartTimestamp = Info.LocalGameplayStartTimestamp = bActive ? 0.f : -1.f;
    Info.AuthGameplayEndTimestamp = Info.LocalGameplayEndTimestamp = bActive ? -1.f : 0.f;
    ((void (*)(AShooterGameState*))(ImageBase + 0x1A234A0))(GameState);
    Info.bGameplayActive = bActive;
}

static void (*StateEnterOG)(UBaseGameStateComponent* State, void* Context, float A, float B);
static void StateEnter(UBaseGameStateComponent* State, void* Context, float A, float B)
{
    // Avant l'original : c'est lui qui cree le spike de la nouvelle manche.
    if (State->GamePhase == EAresGamePhase::GameStarted && GetGameState() && GetGameState()->Phase == EAresGamePhase::RoundEnding)
        ClearGround();

    StateEnterOG(State, Context, A, B);

    AShooterGameMode* GameMode = GetGameMode();
    AShooterGameState* GameState = GetGameState();
    if (!GameMode || !GameState)
        return;

    if (State->GetName().find("BombPlanted") != std::string::npos)
    {
        bBombPlanted = true;
        BombPlantedAt = GetTickCount64();
    }

    TrackedState = State;
    TrackedSince = GetTickCount64();

    const EAresGamePhase Phase = State->GamePhase;
    AresLog("[Nihon][Round] State=%s Phase=%s", State->GetName().c_str(), PhaseName(Phase));

    if (State->DefaultHUDConfig)
        GameState->GameStateHUDConfig = State->DefaultHUDConfig;
    if (Phase == EAresGamePhase::RoundStarting && GameState->Phase != EAresGamePhase::RoundStarting)
        BeginBuyPhase(GameState);
    SetStoreOpen(GameState, (uint8)Phase <= (uint8)EAresGamePhase::RoundStarting);

    // Keep bGameplayActive false during RoundStarting so buy-phase barriers stay up until the timer hits 0:00
    if (Phase == EAresGamePhase::InRound)
        SetGameplayActive(GameState, true);
    else if (Phase != EAresGamePhase::RoundEnding)
        SetGameplayActive(GameState, false);

    if (Phase == EAresGamePhase::RoundEnding && GameState->Phase != Phase)
    {
        DecideRound(GameMode, GameState);
        AnnounceAt = GetTickCount64() + 150;
    }
    else
        AnnouncePhase(Phase);
}

static float RoundStateTime(uint32 VTableOffset)
{
    UBaseGameStateComponent* State = GetRoundState();
    if (!State)
        return 0.f;
    const float Time = ((float (*)(UObject*))((*(void***)State)[VTableOffset / 8]))(State);
    return Time > 0.f ? Time : 0.f;
}
static float GetPhaseRemainingTime(AShooterGameMode*) { return RoundStateTime(0x440); }
static float GetPhaseElapsedTime(AShooterGameMode*) { return RoundStateTime(0x448); }

static UBaseGameStateComponent* FindState(AShooterGameMode* GameMode, EAresGamePhase Phase)
{
    UBaseGameStateComponent* Found = nullptr;
    for (auto& Pair : GameMode->StateMachine->States)
    {
        UBaseGameStateComponent* State = Pair.Key() ? Pair.Key()->Cast<UBaseGameStateComponent>() : nullptr;
        if (State && State->GamePhase == Phase && (!Found || State->GetName().find("Setup") != std::string::npos))
            Found = State;
    }
    return Found;
}

static void LogStates(AShooterGameMode* GameMode)
{
    for (auto& Pair : GameMode->StateMachine->States)
    {
        UBaseGameStateComponent* State = Pair.Key() ? Pair.Key()->Cast<UBaseGameStateComponent>() : nullptr;
        if (!State)
            continue;
        UTimeGameStateComponent* Timed = State->Cast<UTimeGameStateComponent>();
        AresLog("[Manche]   %s phase=%d duree=%.1f suivant=%s", State->GetName().c_str(), (int)State->GamePhase, Timed ? Timed->StateLengthSeconds : -1.f, Timed ? NameOf(Timed->NextGameState).c_str() : "-");
    }
}

static void GoToState(UBaseGameStateComponent* From, UBaseGameStateComponent* To)
{
    ((void (*)(UObject*, UObject*, void*, float))((*(void***)From)[0x460 / 8]))(From, To, nullptr, 0.05f);
}

// Les etats minutes avancent seuls. On ne pousse que le premier passage (chargement
// vers achat) et les etats qui n'ont pas de suite ou restent bloques.
static void TickRounds(AShooterGameMode* GameMode, AShooterGameState* GameState)
{
    const uint64 Now = GetTickCount64();
    static uint64 ReadySince = 0, LastPush = 0, LastClock = 0;

    if (GetPlayers().empty())
    {
        ReadySince = 0;
        return;
    }
    if (!ReadySince)
        ReadySince = Now;

    UBaseGameStateComponent* State = GetRoundState();
    if (!State)
        return;
    if (State != TrackedState)
    {
        TrackedState = State;
        TrackedSince = Now;
    }

    if (Now - LastClock > 250)
    {
        LastClock = Now;
        GameState->GameInfo.DisplayRemainingTime = RoundStateTime(0x440);
        GameState->GameInfo.DisplayElapsedTime = RoundStateTime(0x448);
    }

    if (Now - ReadySince < 3000 || Now - LastPush < 2000)
        return;

    float Length = 5.f;
    EAresGamePhase NextPhase = EAresGamePhase::RoundStarting;
    switch (State->GamePhase)
    {
    case EAresGamePhase::NotStarted: Length = 0.f; NextPhase = EAresGamePhase::GameStarted; break; // Setup : ses minuteries natives lancent la suite
    case EAresGamePhase::RoundStarting: Length = 30.f; NextPhase = EAresGamePhase::InRound; break;
    case EAresGamePhase::InRound: Length = 100.f; NextPhase = EAresGamePhase::RoundEnding; break;
    case EAresGamePhase::RoundEnding: Length = 7.f; break;
    case EAresGamePhase::GameEnded: Length = 10.f; break;
    default: break;
    }
    UTimeGameStateComponent* Timed = State->Cast<UTimeGameStateComponent>();
    if (Timed && Timed->StateLengthSeconds > 0.f && State->GamePhase != EAresGamePhase::NotStarted)
        Length = Timed->StateLengthSeconds;
    if (Now - TrackedSince < (uint64)((Length + 2.f) * 1000.f))
        return;

    static bool bListed = false;
    if (!bListed)
    {
        bListed = true;
        LogStates(GameMode);
    }

    LastPush = Now;
    UBaseGameStateComponent* Next = FindState(GameMode, NextPhase);
    AresLog("[Manche] passage force: %s -> %s (phase %s)", State->GetName().c_str(), NameOf(Next).c_str(), PhaseName(NextPhase));
    if (Next && Next != State)
        GoToState(State, Next);
}

// Un objet sans MyPawn refuse toute activation (0x196E190) : le serveur ignorait donc
// chaque sort et gardait l'arme en main. Seules les armes etaient renseignees au spawn.
static void ClaimItems(AShooterCharacter* Character)
{
    if (!Character || !Character->Inventory)
        return;
    for (UItemSlot* Slot : Character->Inventory->ItemSlots)
    {
        AAresEquippable* Item = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
        if (!Item || Item->MyPawn == Character)
            continue;
        AresLog("[Sorts] %s: proprietaire %s -> %s", Item->GetName().c_str(), NameOf(Item->MyPawn).c_str(), Character->GetName().c_str());
        Item->MyPawn = Character;
        Item->AttributeOwner = Character;
    }
}

// Trace des activations recues par le serveur (entree 6, action 0 = touche enfoncee).
static bool (*HandleInputOG)(UObject* State, uint8 Input, uint8 Action, float Timestamp, uint8 Type);
static bool HandleInput(UObject* State, uint8 Input, uint8 Action, float Timestamp, uint8 Type)
{
    AShooterPlayerController* Ready = nullptr; // joueur dont l'ultime etait vraiment prete
    if (Input == 6 && Action == 0)
        if (AAresEquippable* Pressed = ((AAresEquippable * (*)(UObject*))(ImageBase + 0x1894800))(State))
            if (Pressed->EquippableSlot == EAresItemSlot::Ultimate)
                for (AShooterPlayerController* PC : GetPlayers())
                    if (PC->CachedShooterCharacter == Pressed->MyPawn)
                        if (UResourceComponent* Resource = GetUltimate(PC))
                            if (Resource->AuthResourceAmount > 0)
                                Ready = PC;
    const bool bIgnored = HandleInputOG(State, Input, Action, Timestamp, Type);
    static int Lines = 0;
    if (Input == 6 && Action == 0 && Lines < 20000)
    {
        ++Lines;
        AAresEquippable* Item = ((AAresEquippable * (*)(UObject*))(ImageBase + 0x1894800))(State);
        if (!bIgnored && Ready)
            UltimateUsed[Ready] = true;
        AresLog("[Sorts] activation recue: %s etat=%s proprietaire=%s -> %s", NameOf(Item).c_str(), State->GetName().c_str(), Item ? NameOf(Item->MyPawn).c_str() : "?", bIgnored ? "sans effet" : "acceptee");
    }
    return bIgnored;
}

// Entrees autorisees (AAresPlayerController +0x8C0 : 2 = deplacement, 4 = armes,
// 8 = sorts, 16 = objets). Simple garde-fou : le masque est normalement deja complet.
static void AllowInputs(AShooterPlayerController* PC)
{
    uint8& Mask = *(uint8*)(__int64(PC) + 0x8C0);
    if (Mask == 0x1F)
        return;
    static int Lines = 0;
    if (Lines++ < 20)
        AresLog("[Sorts] entrees autorisees sur le serveur: %02X -> 1F", Mask);
    Mask = 0x1F;
}

// ---------------------------------------------------------------------------
// Pose du spike. Poser = "utiliser" le site en maintenant le clic. Le code serveur de
// UInteractableUserComponent (AuthUseButtonPressed, AuthBeginUsingComponent...) est
// absent de l'exe : rien n'ecrivait CurrentUsingInfo, la pose ne commencait jamais.
// Le jeu suit ensuite tout seul : animation, barre, puis OnUseSuccessful (blueprint).
// ---------------------------------------------------------------------------
static bool FindFloor(FVector From, AActor* IgnoreA, AActor* IgnoreB, FVector& Out);
static UObject* PlantMachine = nullptr; // machine du spike dont le clic est maintenu
static UObject* ReadyMachine = nullptr; // machine du spike sorti, pret a etre pose

static bool HasMachine(AAresEquippable* Item, UObject* Machine)
{
    // Le porteur est relu seulement tant que la machine n'a pas change d'etat.
    return Machine && Item && *(UObject**)(__int64(Machine) + 0xF8) == Item;
}

// Etat des touches tenu a jour par le jeu a partir du flux du client (1 = enfoncee).
static UAresInputStateComponent* GetInput(AShooterCharacter* Character)
{
    UActorComponent* Component = Character->GetComponentByClass(UAresInputStateComponent::StaticClass());
    return Component ? Component->Cast<UAresInputStateComponent>() : nullptr;
}
static bool IsKeyDown(UAresInputStateComponent* Input, int Offset) { return Input && *(uint8*)(__int64(Input) + Offset) == 1; }
static const int kDropKey = 0x204 + 5;  // CurrentEquippableInputStates[Drop]
static const int kSpikeKey = 0x20F + 7; // CurrentActivationInputStates[Level]
static const int kUseKey = 0x21C;       // CurrentInteractableUseStates[Default]

static bool WantsPlant(AShooterCharacter* Character, AAresEquippable* Spike)
{
    if (HasMachine(Spike, PlantMachine))
        return true;
    if (!HasMachine(Spike, ReadyMachine))
        return false;
    UAresInputStateComponent* Input = GetInput(Character);
    return IsKeyDown(Input, kSpikeKey) || IsKeyDown(Input, kUseKey);
}

void OnSpikeState(UObject* Machine, UObject* State) // AresInventory.cpp, serveur
{
    const std::string Name = State ? State->GetName() : "";
    if (Name.find("UsingUsableState") != std::string::npos) // WaitForUsing... puis WhileUsing...
        ReadyMachine = Machine;
    else if (ReadyMachine == Machine)
        ReadyMachine = nullptr;
    if (Name.find("PlantBombWithClick") == 0)
        PlantMachine = Machine;
    else if (PlantMachine == Machine)
        PlantMachine = nullptr;
}

struct FPlant
{
    AShooterPlayerController* PC = nullptr;
    AShooterCharacter* Character = nullptr;
    UInteractableUserComponent* User = nullptr;
    UUsableComponent* Site = nullptr;
    AAresEquippable* Spike = nullptr;
    uint64 Start = 0;
    uint64 Length = 0;
};
static FPlant Plant;                 // pose en cours
static FPlant Planted;               // pose finie, a verifier
static uint64 PlantedCheckAt = 0;

static void LogFunctions(UObject* Object)
{
    if (!Object)
        return;
    std::string Names;
    for (UField* Field = Object->Class->Children; Field && Names.size() < 1500; Field = Field->Next)
        if (Field->IsA(UFunction::StaticClass()))
            Names += " " + Field->GetName();
    AresLog("[Pose] fonctions de %s:%s", Object->Class->GetName().c_str(), Names.c_str());
}

static bool IsInside(UUsableComponent* Site, UInteractableUserComponent* User)
{
    for (UInteractableUserComponent* Other : Site->OverlappingCharacters)
        if (Other == User)
            return true;
    return false;
}

// Accroupissement impose, lu par le calcul des deplacements du jeu (1D00B30). Un attribut
// booleen est "vrai" quand il vaut moins l'infini (185FE60), pas 1.
static void SetForceCrouch(AShooterCharacter* Character, bool bOn)
{
    UAresAttributeSet* Attributes = Character && Character->AbilitiesAndBuffs ? Character->AbilitiesAndBuffs->CachedAttributeSet : nullptr;
    if (Attributes)
        Attributes->ForceCrouch.CurrentValue = bOn ? -std::numeric_limits<float>::infinity() : 0.f;
}

static void SetUsing(UInteractableUserComponent* User, UUsableComponent* Site, EUseFinishType Finish, float Time)
{
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC->CachedShooterCharacter && PC->CachedShooterCharacter == User->OwningShooterCharacter)
            SetForceCrouch(PC->CachedShooterCharacter, Finish == EUseFinishType::InUse);
    User->CurrentUsingInfo.CurrentUsingComponent = Site;
    User->CurrentUsingInfo.UseFinishType = Finish;
    User->CurrentUsingStartTimestamp = Time;
}

static void Broadcast(void* Delegate, void* Params) { ((void (*)(void*, void*))(ImageBase + 0x12B9550))(Delegate, Params); }

static void StartPlant(AShooterGameState* GameState)
{
    static uint64 NextTry = 0;
    static bool bRefused = false; // un seul message par appui
    bool bWanted = false;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        AAresEquippable* Spike = Character->Inventory ? Character->Inventory->CurrentEquippable : nullptr;
        if (!Spike || !IsSpike(Spike) || Character->GetHealth() <= 0.f || IsPlayerDead(PC) || !WantsPlant(Character, Spike))
            continue;
        bWanted = true;
        if (GetTickCount64() < NextTry)
            continue;
        if (GetPlayerRole(GameState, PC) != EAresTeamRole::Attacker)
        {
            if (!bRefused)
                AresLog("[Pose] refusee: le joueur defend");
            bRefused = true;
            NextTry = GetTickCount64() + 200;
            continue;
        }
        UActorComponent* Component = Character->GetComponentByClass(UInteractableUserComponent::StaticClass());
        UInteractableUserComponent* User = Component ? Component->Cast<UInteractableUserComponent>() : nullptr;
        if (!User || !User->OwningShooterCharacter)
            continue;

        int Sites = 0, Inside = 0;
        for (UUsableComponent* Site : GetObjectsOfClass<UUsableComponent>())
        {
            AActor* Owner = Site->GetOwner();
            if (!Owner || Owner->GetName().find("Default__") == 0 || (UClass*)Site->EquippableToSwitchTo != Spike->Class)
                continue;
            ++Sites;
            if (!IsInside(Site, User))
                continue;
            ++Inside;
            const bool bAllowed = ((bool (*)(void*, void*))(ImageBase + 0x18BE4B0))(User, Site);
            if (!bRefused)
                AresLog("[Pose] site %s: dedans, autorise=%d (utilisable=%d)", Owner->GetName().c_str(), (int)bAllowed, (int)Site->bIsUsable);
            if (!bAllowed)
                continue;

            float Length = Site->GetUseTime(User);
            if (!(Length > 0.1f && Length < 30.f))
                Length = 4.f;
            Plant = { PC, Character, User, Site, Spike, GetTickCount64(), (uint64)(Length * 1000.f) };
            SetUsing(User, Site, EUseFinishType::InUse, GameState->GetServerWorldTimeSeconds());
            Broadcast(&Site->OnUseStarted, &User);
            AresLog("[Pose] debut par %s, duree %.1f s, %s", Character->GetName().c_str(), Length, HasMachine(Spike, PlantMachine) ? "clic" : "touche");
            bRefused = false;
            return;
        }
        if (!bRefused)
            AresLog("[Pose] refusee: sites=%d, dedans=%d", Sites, Inside);
        bRefused = true;
        NextTry = GetTickCount64() + 200;
    }
    if (!bWanted)
        bRefused = false;
}

// --- Spike pose -------------------------------------------------------------
// Le blueprint du site annonce bien la pose, mais la bombe posee n'est jamais creee.
static UClass* BombClass = nullptr;

static bool IsChildOf(UStruct* Class, UStruct* Parent)
{
    for (; Class; Class = Class->Super)
        if (Class == Parent)
            return true;
    return false;
}

static AActor* FindPlantedBomb()
{
    if (BombClass)
        for (AActor* Actor : GetObjectsOfClass<AActor>())
            if (Actor->IsA(BombClass) && Actor->GetName().find("Default__") != 0 && !Actor->bActorIsBeingDestroyed)
                return Actor;
    return nullptr;
}

// Objets cites par le code d'un blueprint : on y trouve la classe que le jeu veut creer.
static std::vector<UObject*> ReferencedObjects(UClass* Class, const char* Wanted)
{
    std::vector<UObject*> Found;
    for (UField* Field = Class->Children; Field; Field = Field->Next)
    {
        if (!Field->IsA(UFunction::StaticClass()) || Field->GetName() != Wanted)
            continue;
        uint8* Code = *(uint8**)(__int64(Field) + 0x60);
        const int32 Size = *(int32*)(__int64(Field) + 0x68);
        AresLog("[Pose] code de %s: %d octets", Wanted, Size);
        if (!Code || Size < 8 || Size > 200000 || IsBadReadPtr(Code, Size))
            return Found;
        std::unordered_map<UObject*, bool> Known;
        for (int i = 0; i < UObject::GObjects->Num(); i++)
            if (UObject* Object = BasicFilesImpleUtils::GetObjectByIndex(i))
                Known[Object] = true;
        std::string Names;
        for (int32 i = 0; i + 8 <= Size; i++)
        {
            UObject* Object = nullptr;
            memcpy(&Object, Code + i, 8);
            if (!Object || Known.find(Object) == Known.end() || std::find(Found.begin(), Found.end(), Object) != Found.end())
                continue;
            Found.push_back(Object);
            if (Names.size() < 1500)
                Names += " " + Object->GetName();
        }
        AresLog("[Pose] %s cite:%s", Wanted, Names.c_str());
    }
    return Found;
}

static bool IsBombClass(UObject* Object, AActor* Site)
{
    if (!Object || !Object->IsA(UClass::StaticClass()) || Object->GetName().find("Bomb") == std::string::npos)
        return false;
    UClass* Class = (UClass*)Object;
    return IsChildOf(Class, AActor::StaticClass()) && !IsChildOf(Class, AAresItem::StaticClass()) && !IsChildOf(Class, AEffectContainer::StaticClass())
        && !IsChildOf(Class, AGameModeBase::StaticClass()) && !IsChildOf(Class, AGameStateBase::StaticClass()) && !IsChildOf(Class, APlayerState::StaticClass()) && !IsChildOf(Site->Class, Class);
}

static void FindBombClass(AActor* Site)
{
    static bool bSearched = false;
    if (bSearched)
        return;
    bSearched = true;
    for (UObject* Object : ReferencedObjects(Site->Class, "SpawnPlantedBomb"))
        if (!BombClass && IsBombClass(Object, Site))
            BombClass = (UClass*)Object;
    for (UClass* Class : GetObjectsOfClass<UClass>())
        if (!BombClass && Class->GetName() == "TimedBomb_C")
            BombClass = Class;
    for (UObject* Object : ReferencedObjects(Site->Class, "ExecuteUbergraph_BombDestination"))
        if (!BombClass && IsBombClass(Object, Site) && Object->GetName().find("Outline") == std::string::npos)
            BombClass = (UClass*)Object;
    AresLog("[Pose] classe du spike pose: %s", NameOf(BombClass).c_str());
}

// Remplit les references encore vides d'un blueprint (poseur, site, bombe posee...).
static void FillReferences(UObject* Target, const std::vector<UObject*>& Values, UClass* Only)
{
    for (UStruct* Class = Target->Class; Class && Class->GetName().find("_C") != std::string::npos; Class = Class->Super)
        for (UField* Field = Class->Children; Field; Field = Field->Next)
        {
            if (!Field->IsA(UObjectProperty::StaticClass()) || Field->IsA(UClassProperty::StaticClass()))
                continue;
            UObjectProperty* Property = (UObjectProperty*)Field;
            UClass* Wanted = Property->PropertyClass;
            const bool bPrecise = Only ? Wanted == Only : Wanted && (IsChildOf(Wanted, AShooterCharacter::StaticClass()) || IsChildOf(Wanted, AController::StaticClass()) || IsChildOf(Wanted, APlayerState::StaticClass()) || Wanted->GetName().find("BombDestination") != std::string::npos);
            UObject*& Slot = *(UObject**)(__int64(Target) + Property->Offset);
            if (!bPrecise || Slot || Field->GetName().find("efus") != std::string::npos) // un desamorceur coupe les bips
                continue;
            for (UObject* Value : Values)
                if (Value && Value->IsA(Wanted))
                {
                    Slot = Value;
                    AresLog("[Pose] %s.%s = %s", Target->GetName().c_str(), Field->GetName().c_str(), Value->GetName().c_str());
                    break;
                }
        }
}

static void SpawnPlantedBomb(AShooterGameMode* GameMode)
{
    AActor* Site = Planted.Site->GetOwner();
    FindBombClass(Site);
    if (AActor* Existing = FindPlantedBomb())
    {
        AresLog("[Pose] spike pose cree par le jeu: %s", Existing->GetName().c_str());
        return;
    }
    if (!BombClass)
        return;

    AShooterCharacter* Character = Planted.Character;
    const FVector At = Character->K2_GetActorLocation();
    FVector Floor(At.X, At.Y, At.Z - 88.f);
    FindFloor(FVector(At.X, At.Y, At.Z - 60.f), Character, Planted.Spike, Floor);
    const FRotator Rotation(0.f, Character->K2_GetActorRotation().Yaw, 0.f);

    AActor* Bomb = SpawnActorUnfinished<AActor>(BombClass, Floor, Rotation, nullptr);
    if (!Bomb)
    {
        AresLog("[Pose] creation du spike pose: ECHEC");
        return;
    }
    Bomb->Instigator = Character;
    FillReferences(Bomb, { Character, Character->Controller, Character->PlayerState, Site }, nullptr);
    FinishSpawnActor(Bomb, Floor, Rotation);
    Bomb->bAlwaysRelevant = true;
    Bomb->SetReplicates(true);
    Bomb->SetReplicateMovement(true);
    Bomb->ForceNetUpdate();
    FillReferences(Site, { Bomb }, BombClass);
    FillReferences(GameMode, { Bomb }, BombClass);
    if (GameMode->GameState)
        FillReferences(GameMode->GameState, { Bomb }, BombClass);
    const FVector Final = Bomb->K2_GetActorLocation();
    AresLog("[Pose] spike pose cree par le GS: %s en (%.0f %.0f %.0f), cache=%d", Bomb->GetName().c_str(), Final.X, Final.Y, Final.Z, (int)Bomb->bHidden);
    LogFunctions(Bomb);
}

// --- Effets et sons du spike --------------------------------------------------
// L'envoi des effets aux clients est retire de l'exe ("Attempted to replicate effect"),
// mais les appels reseau existent encore. Limite au spike : le reste marche deja.
static std::vector<int64> SentEffects; // effets continus, pour pouvoir les arreter

static AActor* ForwardEffectsOf = nullptr; // Bots.inl : tous les effets de cet acteur partent

// Effets des sorts : le serveur les refuse aussi. Ceux de Jett (Wushu) sont deja joues par
// le client seul ; les armes de meme.
static bool IsAbilityEffect(UClass* Effect)
{
    static std::unordered_map<UClass*, bool> Known;
    auto It = Known.find(Effect);
    if (It != Known.end())
        return It->second;
    const std::string Path = Effect->Outer ? Effect->Outer->Name.GetRawString() : "";
    return Known[Effect] = Path.find("/Game/Characters/") == 0 && Path.find("Wushu") == std::string::npos;
}

static bool IsBombEffect(UEffectManagerComponent* Manager, UClass* Effect)
{
    if (!Manager || !Effect)
        return false;
    AActor* Owner = Manager->GetOwner();
    if (ForwardEffectsOf && Owner == ForwardEffectsOf)
        return true;
    return IsAbilityEffect(Effect) || Effect->GetName().find("Bomb") != std::string::npos || (BombClass && Owner && Owner->IsA(BombClass));
}

static std::unordered_map<AActor*, uint64> RevealedAt; // Sova.inl : derniere silhouette envoyee
static std::vector<AActor*> BlastVictims; // Bots.inl : touches par l'explosion d'apres le jeu
static void SendEffect(UEffectManagerComponent* Manager, UObject* PC, UClass* Effect, const void* Data, const FVector* Location, const FRotator* Rotation, const void* Socket, const FEffectID* ID, float MoveTime, int Alliance)
{
    // Cet effet cache le personnage pour toujours : le GS tue la victime et le client joue sa mort.
    if (Effect->GetName().find("FXC_RadianiteBombKill") == 0)
    {
        BlastVictims.push_back(Manager->GetOwner());
        return;
    }
    // Parametres remplis a la main : les tableaux de Data restent a l'appelant.
    alignas(16) uint8 Parms[0xC0] = {};
    *(UClass**)Parms = Effect;
    memcpy(Parms + 0x08, Data, 0x48);
    const FTransform Transform = ConstructTrans(*Location, *Rotation, FVector(1.f, 1.f, 1.f));
    memcpy(Parms + 0x50, &Transform, 0x30);
    memcpy(Parms + 0x80, Socket, 0x0C);
    uint8* Rest = Parms + 0x90;
    if (ID)
    {
        memcpy(Rest, ID, sizeof(FEffectID));
        Rest += sizeof(FEffectID);
    }
    *(UObject**)Rest = PC;
    *(float*)(Rest + 8) = MoveTime;
    *(uint8*)(Rest + 12) = (uint8)Alliance;
    const std::string EffectName = Effect->GetName();
    if (EffectName.find("RevealTarget") != std::string::npos || (EffectName.find("FXC_Gumshoe_") == 0 && (EffectName.find("_RevealLocation") != std::string::npos || EffectName.find("_ConcussReveal") != std::string::npos)))
        RevealedAt[Manager->GetOwner()] = GetTickCount64();
    UFunction* Function = Manager->Class->FindFunction(ID ? "ClientPlayContinuousEffect" : "ClientPlayOneShotEffect");
    static int Lines = 0;
    if (Lines++ < 200)
        AresLog("[Effet] %s envoye (%s) sur %s, lanceur=%s: %s", Effect->GetName().c_str(), ID ? "continu" : "bref", NameOf(Manager->GetOwner()).c_str(), NameOf(PC).c_str(), Function ? "ok" : "ECHEC");
    if (Function)
        Manager->ProcessEvent(Function, Parms);
}

// Effet joue pendant la creation du spike pose : le client ne connait pas encore l'objet.
struct FPendingEffect
{
    UEffectManagerComponent* Manager;
    UObject* PC;
    UClass* Effect;
    alignas(16) uint8 Data[0x48];
    FVector Location;
    FRotator Rotation;
    uint8 Socket[0x0C];
    FEffectID ID;
    float MoveTime;
    int Alliance;
    uint64 Time;
    int Index;
};
static std::vector<FPendingEffect> PendingEffects;
static std::vector<std::pair<UEffectManagerComponent*, FEffectID>> BombEffects; // du spike pose, a couper au desamorcage

static void TickPendingEffects()
{
    const uint64 Now = GetTickCount64();
    for (size_t i = 0; i < PendingEffects.size();)
    {
        if (Now < PendingEffects[i].Time)
        {
            ++i;
            continue;
        }
        const FPendingEffect Entry = PendingEffects[i];
        PendingEffects.erase(PendingEffects.begin() + i);
        if (UObject::GObjects->GetByIndex(Entry.Index) != Entry.Manager) // objet detruit entre-temps
            continue;
        AActor* Owner = Entry.Manager->GetOwner();
        if (Owner && !Owner->bActorIsBeingDestroyed)
            SendEffect(Entry.Manager, Entry.PC, Entry.Effect, Entry.Data, &Entry.Location, &Entry.Rotation, Entry.Socket, &Entry.ID, Entry.MoveTime, Entry.Alliance);
    }
}

// Effets que le joueur joue deja lui-meme (couteau, sorts de Jett) : envoyes pour l'autre joueur,
// avec une marque dans MoveTime pour que l'auteur les ignore. Voir OnRelayedEffect.
static const float kRelayMark = -1.5f;
static bool IsKnife(UObject* Weapon); // Bots.inl
static bool ShouldRelay(UEffectManagerComponent* Manager, UClass* Effect, bool bLocal)
{
    AActor* Owner = Manager && Effect ? Manager->GetOwner() : nullptr;
    AShooterCharacter* Character = Owner ? Owner->Cast<AShooterCharacter>() : nullptr;
    if (!Character || !Character->Controller || !Character->Controller->IsA(APlayerController::StaticClass()))
        return false;
    const std::string Name = Effect->GetName(), Path = Effect->Outer ? Effect->Outer->Name.GetRawString() : "";
    bool bRelay = Path.find("Wushu") != std::string::npos;
    if (!bRelay && Character->Inventory && IsKnife(Character->Inventory->CurrentEquippable))
        bRelay = Name.find("HitConfirm") == std::string::npos && Name.find("Equip") == std::string::npos;
    bRelay = bRelay && !bLocal && GetPlayers().size() > 1;
    static std::unordered_map<UClass*, int> Seen;
    if (Seen[Effect]++ < (bRelay ? 2 : 1))
        AresLog("[Effet] %s (%s) sur %s: local=%d, relaye=%d", Name.c_str(), Path.c_str(), Character->GetName().c_str(), (int)bLocal, (int)bRelay);
    return bRelay;
}

bool OnRelayedEffect(UObject* Manager, UFunction* Function, void* Params) // Launch.cpp, client ; vrai = a ignorer
{
    static UFunction* Continuous = nullptr;
    if (!Continuous && Function->GetName() == "ClientPlayContinuousEffect")
        Continuous = Function;
    float* MoveTime = Params ? (float*)((uint8*)Params + (Function == Continuous ? 0xB8 : 0x98)) : nullptr;
    if (!MoveTime || *MoveTime != kRelayMark)
        return false;
    *MoveTime = -1.f;
    APlayerController* Local = UWorld::GetWorld() ? UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0) : nullptr;
    const bool bOwn = !Local || !Local->Pawn || !Manager || Manager->Outer == Local->Pawn;
    static int Lines = 0;
    if (Lines++ < 60)
        AresLog("[Effet] relaye recu: %s sur %s%s", NameOf(*(UClass**)Params).c_str(), NameOf(Manager ? Manager->Outer : nullptr).c_str(), bOwn ? ", le mien: ignore" : "");
    return bOwn;
}

static FEffectID* (*PlayContinuousOG)(UEffectManagerComponent*, FEffectID*, UObject*, UClass*, const void*, const FVector*, const FRotator*, const void*, bool, bool, float, float, int);
static FEffectID* PlayContinuous(UEffectManagerComponent* Manager, FEffectID* Out, UObject* PC, UClass* Effect, const void* Data, const FVector* Location, const FRotator* Rotation, const void* Socket, bool bLocal, bool bTransient, float Elapsed, float MoveTime, int Alliance)
{
    FEffectID* Result = PlayContinuousOG(Manager, Out, PC, Effect, Data, Location, Rotation, Socket, bLocal, bTransient, Elapsed, MoveTime, Alliance);
    if (!bLocal && Result && Result->EffectID && IsBombEffect(Manager, Effect))
    {
        const FEffectID ID = *Result; // l'identifiant est cree meme quand l'envoi est refuse
        if (SentEffects.size() > 200)
            SentEffects.erase(SentEffects.begin());
        SentEffects.push_back(ID.EffectID);
        AActor* Owner = Manager->GetOwner();
        const bool bBomb = BombClass && Owner && Owner->IsA(BombClass);
        if (bBomb)
            BombEffects.push_back({ Manager, ID });
        if (bBomb || (Owner && !Owner->IsA(APawn::StaticClass()) && !Owner->IsA(AAresEquippable::StaticClass()))) // projectile ou objet tout neuf
        {
            FPendingEffect Entry{ Manager, PC, Effect };
            ((void (*)(void*, const void*))(ImageBase + 0x18E1F80))(Entry.Data, Data); // copie complete
            Entry.Location = *Location;
            Entry.Rotation = *Rotation;
            memcpy(Entry.Socket, Socket, sizeof(Entry.Socket));
            Entry.ID = ID;
            Entry.MoveTime = MoveTime;
            Entry.Alliance = Alliance;
            Entry.Time = GetTickCount64() + (bBomb ? 500 : 80);
            Entry.Index = Manager->Index;
            PendingEffects.push_back(Entry);
        }
        else
            SendEffect(Manager, PC, Effect, Data, Location, Rotation, Socket, &ID, MoveTime, Alliance);
    }
    else if (Result && Result->EffectID && ShouldRelay(Manager, Effect, bLocal))
    {
        const FEffectID ID = *Result;
        if (SentEffects.size() > 200)
            SentEffects.erase(SentEffects.begin());
        SentEffects.push_back(ID.EffectID);
        SendEffect(Manager, nullptr, Effect, Data, Location, Rotation, Socket, &ID, kRelayMark, Alliance);
    }
    return Result;
}

static void (*PlayOneShotOG)(UEffectManagerComponent*, UObject*, UClass*, const void*, const FVector*, const FRotator*, const void*, bool, float, float, int);
static void PlayOneShot(UEffectManagerComponent* Manager, UObject* PC, UClass* Effect, const void* Data, const FVector* Location, const FRotator* Rotation, const void* Socket, bool bLocal, float Elapsed, float MoveTime, int Alliance)
{
    if (!bLocal && IsBombEffect(Manager, Effect))
        SendEffect(Manager, PC, Effect, Data, Location, Rotation, Socket, nullptr, MoveTime, Alliance);
    else if (ShouldRelay(Manager, Effect, bLocal))
        SendEffect(Manager, nullptr, Effect, Data, Location, Rotation, Socket, nullptr, kRelayMark, Alliance);
    else
        PlayOneShotOG(Manager, PC, Effect, Data, Location, Rotation, Socket, bLocal, Elapsed, MoveTime, Alliance);
}

static bool SendStop(UEffectManagerComponent* Manager, const FEffectID* ID)
{
    if (!Manager || !ID || ID->bLocalEffect)
        return false;
    auto It = std::find(SentEffects.begin(), SentEffects.end(), ID->EffectID);
    if (It == SentEffects.end())
        return false;
    SentEffects.erase(It);
    for (size_t i = 0; i < PendingEffects.size(); i++)
        if (PendingEffects[i].ID.EffectID == ID->EffectID) // jamais parti
        {
            PendingEffects.erase(PendingEffects.begin() + i);
            return true;
        }
    struct { FEffectID ID; UObject* PC; uint8 Type; float Time; } Parms{ *ID, nullptr, 0, -1.f };
    static_assert(sizeof(Parms) == 0x30, "ClientStopContinuousEffect");
    if (UFunction* Function = Manager->Class->FindFunction("ClientStopContinuousEffect"))
        Manager->ProcessEvent(Function, &Parms);
    return true;
}

static void (*StopEffectAOG)(UEffectManagerComponent*, const FEffectID*, uint64, uint64);
static void StopEffectA(UEffectManagerComponent* Manager, const FEffectID* ID, uint64 C, uint64 D)
{
    if (!SendStop(Manager, ID))
        StopEffectAOG(Manager, ID, C, D);
}
static void (*StopEffectBOG)(UEffectManagerComponent*, const FEffectID*, uint64, uint64);
static void StopEffectB(UEffectManagerComponent* Manager, const FEffectID* ID, uint64 C, uint64 D)
{
    if (!SendStop(Manager, ID))
        StopEffectBOG(Manager, ID, C, D);
}

// --- Lacher et ramasser -------------------------------------------------------
// AuthDrop, AuthDropEquippable et AuthPickupEquippable sont vides dans cet exe. Comme pour
// l'achat, l'objet n'est pas deplace : on en cree un neuf et on retire l'ancien.
struct FGroundItem
{
    AAresEquippable* Item;
    AShooterPlayerController* Dropper;
    bool bLeft; // celui qui l'a lache s'est eloigne : il peut le reprendre en marchant
    bool bFlying = false; // lancee, pas encore au sol
    FVector Speed;
    FRotator Turn;
    uint64 ThrownAt = 0;
};
static std::vector<FGroundItem> GroundItems;
static std::unordered_map<AShooterPlayerController*, uint64> UsePressedAt;

static bool PressedUse(AShooterPlayerController* PC)
{
    auto It = UsePressedAt.find(PC);
    return It != UsePressedAt.end() && GetTickCount64() - It->second < 400;
}

static bool IsLeaving(AAresEquippable* Item) // deja sorti de l'inventaire, bientot detruit
{
    for (FReplacedItem& Entry : Replaced)
        if (Entry.Old == Item)
            return true;
    return false;
}

static bool RemoveFromSlots(AShooterCharacter* Character, AAresEquippable* Item)
{
    UAresInventory* Inventory = Character->Inventory;
    bool bFound = false;
    for (UItemSlot* Slot : Inventory->ItemSlots)
    {
        if (!Slot || !Slot->Contents || Slot->Contents != Item)
            continue;
        Slot->Contents = nullptr;
        Slot->OnRep_Contents();
        bFound = true;
    }
    if (bFound)
    {
        Inventory->OnRep_ItemSlots();
        Character->OnInventoryItemsChanged();
    }
    return bFound;
}

static AAresEquippable* NextWeapon(UAresInventory* Inventory)
{
    for (EAresItemSlot Index : { EAresItemSlot::Primary, EAresItemSlot::Secondary, EAresItemSlot::Melee })
    {
        UItemSlot* Slot = Inventory->ItemSlots[(uint8)Index];
        if (AAresEquippable* Item = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr)
            return Item;
    }
    return nullptr;
}

static void CopyAmmo(AAresEquippable* From, AAresEquippable* To)
{
    FillAmmo(To);
    std::unordered_map<std::string, int32> Amounts;
    const std::vector<UAmmoComponent*> All = GetObjectsOfClass<UAmmoComponent>();
    for (UAmmoComponent* Ammo : All)
        if (Ammo->Outer == From)
            Amounts[Ammo->GetName()] = Ammo->AuthResourceAmount;
    for (UAmmoComponent* Ammo : All)
        if (Ammo->Outer == To && Amounts.count(Ammo->GetName()))
            Ammo->AuthResourceAmount = Ammo->PredictedResourceAmount = Amounts[Ammo->GetName()];
}

extern AAresEquippable* CopySkinFrom; // AresInventory.cpp

static AAresEquippable* SpawnOnGround(AAresEquippable* Item, const FVector& Floor, float Yaw)
{
    const bool bSpike = IsSpike(Item);
    CopySkinFrom = Item; // l'arme au sol garde l'apparence de celle qui est lachee
    AActor* Actor = SpawnActor(Item->Class, FVector(Floor.X, Floor.Y, Floor.Z + 10.f), FRotator(0.f, Yaw, bSpike ? 0.f : 90.f), nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    CopySkinFrom = nullptr;
    AAresEquippable* Fresh = Actor ? Actor->Cast<AAresEquippable>() : nullptr;
    if (!Fresh)
    {
        AresLog("[Sol] %s: creation ECHOUEE", Item->GetName().c_str());
        return nullptr;
    }
    Fresh->SetActorEnableCollision(false);
    Fresh->SetReplicateMovement(true);
    Fresh->ForceNetUpdate();
    if (!bSpike)
        CopyAmmo(Item, Fresh);
    return Fresh;
}

// Jet d'arme. Reglages d'origine (EquippablePickupProjectile) : 1000 unites par seconde vers le
// regard, gravite normale, rotation 180/180/45 degres par seconde, rebond sur les murs, arret au
// sol. Le GS calcule le vol, le client le suit (Thrown.inl).
static UClass* ClassNamed(const char* Name); // Sova.inl
double ScanClock();                          // Shared.hpp

static void ThrowItem(AAresEquippable* Fresh, AShooterPlayerController* Dropper, const FVector& Speed, float Yaw)
{
    FGroundItem Entry{ Fresh, Dropper, false };
    Entry.bFlying = true;
    Entry.Speed = Speed;
    Entry.Turn = FRotator(0.f, Yaw, IsSpike(Fresh) ? 0.f : 90.f);
    Entry.ThrownAt = GetTickCount64();
    Fresh->NetUpdateFrequency = 100.f;
    Fresh->SetNetDormancy(ENetDormancy::DORM_Awake);
    Fresh->ForceNetUpdate();
    GroundItems.push_back(Entry);
}

// Objet pose du jeu, sous l'arme : bruit de chute, halo, nom et touche de ramassage.
static void AddSupport(AAresEquippable* Item, AShooterPlayerController* Dropper)
{
    UClass* Class = IsSpike(Item) ? nullptr : ClassNamed("EquippableGroundPickup_C");
    if (!Class)
        return;
    const FVector At = Item->K2_GetActorLocation();
    const FRotator Turn = Item->K2_GetActorRotation();
    AAresOnGroundEquippable* Ground = SpawnActorUnfinished<AAresOnGroundEquippable>(Class, At, Turn, nullptr);
    if (!Ground)
        return;
    Ground->MyEquippable = Item;
    Ground->LastOwner = Dropper ? Dropper->CachedShooterCharacter : nullptr;
    FinishSpawnActor(Ground, At, Turn);
    if (Ground->Collision)
        Ground->Collision->SetSimulatePhysics(false);
    Ground->SetReplicates(true);
    Ground->ForceNetUpdate();
}

static void RemoveSupport(AAresEquippable* Item)
{
    for (AAresOnGroundEquippable* Ground : GetObjectsOfClass<AAresOnGroundEquippable>())
        if (Ground->MyEquippable == Item && Ground->GetName().find("Default__") != 0 && !Ground->bActorIsBeingDestroyed)
        {
            Ground->MyEquippable = nullptr; // sa destruction ne doit pas emporter l'arme
            Ground->K2_DestroyActor();
        }
}

static void TickThrown()
{
    static double Last = 0.0;
    const double Clock = ScanClock();
    const float DeltaTime = (float)min(0.1, (Clock - Last) / 1000.0);
    Last = Clock;
    bool bAny = false;
    for (const FGroundItem& Entry : GroundItems)
        bAny |= Entry.bFlying;
    if (!bAny || DeltaTime <= 0.f)
        return;
    TArray<AActor*> Ignored; // une arme ne rebondit pas sur les personnages
    for (AShooterPlayerController* PC : GetPlayers())
        if (PC && PC->CachedShooterCharacter)
            Ignored.Add(PC->CachedShooterCharacter);
    for (FGroundItem& Entry : GroundItems)
        if (Entry.bFlying)
            Ignored.Add(Entry.Item);
    for (FGroundItem& Entry : GroundItems)
    {
        if (!Entry.bFlying)
            continue;
        FVector At = Entry.Item->K2_GetActorLocation(), Floor;
        const uint64 Age = GetTickCount64() - Entry.ThrownAt;
        bool bLand = false;
        const int Steps = max(1, (int)ceilf(DeltaTime * 60.f));
        const float Step = DeltaTime / Steps;
        for (int i = 0; i < Steps && !bLand; i++)
        {
            Entry.Speed.Z -= 980.f * Step;
            const FVector To(At.X + Entry.Speed.X * Step, At.Y + Entry.Speed.Y * Step, At.Z + Entry.Speed.Z * Step);
            const float Pace = max(1.f, sqrtf(Entry.Speed.X * Entry.Speed.X + Entry.Speed.Y * Entry.Speed.Y + Entry.Speed.Z * Entry.Speed.Z));
            const FVector End(To.X + Entry.Speed.X / Pace * 10.f, To.Y + Entry.Speed.Y / Pace * 10.f, To.Z + Entry.Speed.Z / Pace * 10.f); // epaisseur de l'arme
            FHitResult Hit{};
            if (!UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), At, End, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f))
            {
                At = To;
                continue;
            }
            const FVector Normal(Hit.ImpactNormal.X, Hit.ImpactNormal.Y, Hit.ImpactNormal.Z);
            if (Normal.Z > 0.65f)
            {
                Floor = FVector(Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z);
                bLand = true;
                break;
            }
            const float Into = Entry.Speed.X * Normal.X + Entry.Speed.Y * Normal.Y + Entry.Speed.Z * Normal.Z;
            Entry.Speed = FVector((Entry.Speed.X - 1.35f * Into * Normal.X) * 0.7f, (Entry.Speed.Y - 1.35f * Into * Normal.Y) * 0.7f, (Entry.Speed.Z - 1.35f * Into * Normal.Z) * 0.7f);
            At = FVector(Hit.ImpactPoint.X + Normal.X * 11.f, Hit.ImpactPoint.Y + Normal.Y * 11.f, Hit.ImpactPoint.Z + Normal.Z * 11.f);
        }
        if (!bLand && Age > 4000) // tombee hors de la carte, ou coincee : aux pieds du lanceur
        {
            const FVector Near = Entry.Dropper && Entry.Dropper->CachedShooterCharacter ? Entry.Dropper->CachedShooterCharacter->K2_GetActorLocation() : At;
            Floor = Near;
            FindFloor(FVector(Near.X, Near.Y, Near.Z - 60.f), Entry.Item, nullptr, Floor);
            bLand = true;
        }
        if (bLand)
        {
            Entry.bFlying = false;
            Entry.Item->K2_SetActorLocationAndRotation(FVector(Floor.X, Floor.Y, Floor.Z + (IsSpike(Entry.Item) ? 10.f : 4.f)), FRotator(0.f, Entry.Turn.Yaw, IsSpike(Entry.Item) ? 0.f : 90.f), false, nullptr, true);
            Entry.Item->ForceNetUpdate();
            AddSupport(Entry.Item, Entry.Dropper);
            AresLog("[Sol] %s posee en (%.0f %.0f %.0f) apres %d ms", Entry.Item->GetName().c_str(), Floor.X, Floor.Y, Floor.Z, (int)Age);
            continue;
        }
        Entry.Turn = FRotator(fmodf(Entry.Turn.Pitch + 180.f * DeltaTime, 360.f), fmodf(Entry.Turn.Yaw + 180.f * DeltaTime, 360.f), fmodf(Entry.Turn.Roll + 45.f * DeltaTime, 360.f));
        Entry.Item->K2_SetActorLocationAndRotation(At, Entry.Turn, false, nullptr, true);
        Entry.Item->ForceNetUpdate();
    }
}

static bool DropItem(AShooterPlayerController* PC, AAresEquippable* Item, bool bSwitch, bool bAtFeet = false)
{
    AShooterCharacter* Character = PC->CachedShooterCharacter;
    const FVector At = Character->K2_GetActorLocation();
    const FRotator View = PC->GetControlRotation();
    const float Yaw = View.Yaw, Turn = Yaw * 0.01745329f, Lift = View.Pitch * 0.01745329f;
    const FVector Way(cosf(Lift) * cosf(Turn), cosf(Lift) * sinf(Turn), sinf(Lift));
    const FVector Floor(At.X, At.Y, At.Z + 40.f); // part du personnage : jamais derriere un mur
    AAresEquippable* Fresh = SpawnOnGround(Item, Floor, Yaw);
    if (!Fresh)
        return false;
    const float Pace = bSwitch && !bAtFeet ? 1000.f : 250.f; // echange ou mort : elle tombe juste devant

    RemoveFromSlots(Character, Item);
    BoughtThisRound.erase(Item);
    if (bSwitch)
        Replaced.push_back({ PC, Character, Item, NextWeapon(Character->Inventory), GetTickCount64() - 250, 0 });
    ThrowItem(Fresh, PC, FVector(Way.X * Pace, Way.Y * Pace, Way.Z * Pace), Yaw);
    AresLog("[Sol] %s lancee par %s de (%.0f %.0f %.0f)", Fresh->GetName().c_str(), Character->GetName().c_str(), Floor.X, Floor.Y, Floor.Z);
    return true;
}

static void TickDropKeys()
{
    static std::unordered_map<AShooterPlayerController*, uint8> Before;
    struct FHeld { AAresEquippable* Spike = nullptr; uint64 At = 0, DroppedAt = 0; };
    static std::unordered_map<AShooterPlayerController*, FHeld> Held;
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        UAresInputStateComponent* Input = GetInput(Character);
        const uint8 Keys = (IsKeyDown(Input, kDropKey) ? 1 : 0) | (IsKeyDown(Input, kUseKey) ? 2 : 0);
        const uint8 Pressed = Keys & ~Before[PC];
        Before[PC] = Keys;
        if (Pressed & 2)
            UsePressedAt[PC] = GetTickCount64();
        FHeld& Last = Held[PC];
        if (!(Pressed & 1) && Character->Inventory && Character->Inventory->CurrentEquippable && IsSpike(Character->Inventory->CurrentEquippable))
        {
            Last.Spike = Character->Inventory->CurrentEquippable;
            Last.At = GetTickCount64();
        }
        if (!(Pressed & 1) || !Character->Inventory || Character->GetHealth() <= 0.f || IsPlayerDead(PC) || Plant.Character == Character)
            continue;
        AAresEquippable* Item = Character->Inventory->CurrentEquippable;
        // Le client range le spike au moment ou il envoie la touche : c'est lui qu'on voulait lancer.
        if (Last.Spike && GetTickCount64() - Last.At < 300 && OwnsItem(Character, Last.Spike))
            Item = Last.Spike;
        else if (Item && Item->EquippableSlot == EAresItemSlot::Melee && GetTickCount64() - Last.DroppedAt > 700) // couteau en main
        {
            AAresEquippable* Next = NextWeapon(Character->Inventory);
            UItemSlot* Slot = Character->Inventory->ItemSlots[(uint8)EAresItemSlot::Level];
            if (Next == Item && Slot && Slot->Contents)
                Next = Slot->Contents->Cast<AAresEquippable>();
            if (Next)
                Item = Next;
        }
        const bool bCan = Item && OwnsItem(Character, Item) && (Item->EquippableSlot == EAresItemSlot::Primary || Item->EquippableSlot == EAresItemSlot::Secondary || IsSpike(Item));
        AresLog("[Sol] touche lacher recue: %s%s", NameOf(Item).c_str(), bCan ? "" : " (ne se lache pas)");
        if (bCan && DropItem(PC, Item, true))
        {
            Last.Spike = nullptr;
            Last.DroppedAt = GetTickCount64();
        }
    }
}

static void TickGroundWeapons()
{
    static uint64 LastTick = 0;
    const uint64 Now = GetTickCount64();
    if (Now - LastTick < 100)
        return;
    LastTick = Now;

    for (size_t i = 0; i < GroundItems.size(); i++)
    {
        FGroundItem& Entry = GroundItems[i];
        if (Entry.bFlying)
            continue;
        const FVector At = Entry.Item->K2_GetActorLocation();
        for (AShooterPlayerController* PC : GetPlayers())
        {
            AShooterCharacter* Character = PC->CachedShooterCharacter;
            const FVector Feet = Character->K2_GetActorLocation();
            const float Distance = sqrtf((Feet.X - At.X) * (Feet.X - At.X) + (Feet.Y - At.Y) * (Feet.Y - At.Y));
            if (PC == Entry.Dropper && Distance > 220.f)
                Entry.bLeft = true;
            if (IsSpike(Entry.Item)) // ramasse par TickSpikePickup
                continue;
            if (!Character->Inventory || Distance > 160.f || fabsf(Feet.Z - At.Z) > 250.f || Character->GetHealth() <= 0.f || IsPlayerDead(PC))
                continue;
            UItemSlot* Slot = Character->Inventory->ItemSlots[(uint8)Entry.Item->EquippableSlot];
            const bool bUse = PressedUse(PC);
            if (!Slot || (!bUse && (Slot->Contents || (PC == Entry.Dropper && !Entry.bLeft))))
                continue;

            AAresEquippable* Item = Entry.Item;
            GroundItems.erase(GroundItems.begin() + i); // Entry n'est plus valable
            UsePressedAt.erase(PC);
            AAresEquippable* Old = Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
            if (Old && !DropItem(PC, Old, false)) // echange
            {
                GroundItems.push_back({ Item, PC, false });
                return;
            }
            TSubclassOf<AAresEquippable> Class = Item->Class;
            CopySkinFrom = Item;
            AAresEquippable* Carried = Character->Inventory->AuthCreateAndAddEquippable(Class);
            CopySkinFrom = nullptr;
            AresLog("[Sol] %s ramasse par %s: %s", Item->GetName().c_str(), Character->GetName().c_str(), NameOf(Carried).c_str());
            if (Carried)
            {
                ClaimItems(Character);
                CopyAmmo(Item, Carried);
            }
            if (Old || Carried)
                Replaced.push_back({ PC, Character, Old, Carried, Now - (Old ? 250 : 0), 0 });
            if (Carried)
            {
                RemoveSupport(Item);
                Item->K2_DestroyActor();
            }
            else
                GroundItems.push_back({ Item, PC, false });
            return;
        }
    }
}

static void ForgetGroundItem(AAresEquippable* Item)
{
    for (size_t i = 0; i < GroundItems.size(); i++)
        if (GroundItems[i].Item == Item)
        {
            GroundItems.erase(GroundItems.begin() + i);
            return;
        }
}

static void HideShapes(AActor* Item); // Thrown.inl

// Client : une arme sans porteur peut avoir son maillage cache ou reste a l'origine.
static void ShowGroundWeapons()
{
    static uint64 LastTick = 0;
    static std::unordered_map<AAresEquippable*, int> Seen;
    const uint64 Now = GetTickCount64();
    if (Now - LastTick < 1000)
        return;
    LastTick = Now;
    for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
    {
        const bool bWeapon = Item->EquippableSlot == EAresItemSlot::Primary || Item->EquippableSlot == EAresItemSlot::Secondary || Item->EquippableSlot == EAresItemSlot::Level;
        if (!bWeapon || Item->Owner || Item->MyPawn || Item->bActorIsBeingDestroyed || Item->GetName().find("Default__") == 0 || !Item->Mesh3P || Seen[Item] >= 4)
            continue;
        const int Times = ++Seen[Item];
        USkeletalMeshComponent* Mesh = Item->Mesh3P;
        const FVector At = Item->K2_GetActorLocation(), MeshAt = Mesh->K2_GetComponentLocation();
        const bool bFar = fabsf(MeshAt.X - At.X) + fabsf(MeshAt.Y - At.Y) + fabsf(MeshAt.Z - At.Z) > 100.f;
        if (Times == 1)
            AresLog("[Sol] vu: %s en (%.0f %.0f %.0f), maillage=%s (%.0f %.0f %.0f) visible=%d", Item->GetName().c_str(), At.X, At.Y, At.Z, NameOf(Mesh->SkeletalMesh).c_str(), MeshAt.X, MeshAt.Y, MeshAt.Z, (int)Mesh->IsVisible());
        if (bFar)
        {
            Mesh->SetSimulatePhysics(false);
            Mesh->K2_SetWorldLocation(At, false, nullptr, true);
        }
        if (Item->EquippableSlot == EAresItemSlot::Level)
        {
            HideShapes(Item);
            continue; // CheckSpike s'occupe du reste
        }
        Item->SetActorEnableCollision(false);
        Item->SetActorHiddenInGame(false);
        Mesh->SetHiddenInGame(false, true);
        Mesh->SetVisibility(true, true);
        HideShapes(Item);
        if (Item->Mesh1P)
            Item->Mesh1P->SetHiddenInGame(true, true);
    }
}

// Le blueprint du site doit creer la bombe posee et changer d'etat. Sinon on le fait.
static void CheckPlanted(AShooterGameMode* GameMode)
{
    PlantedCheckAt = 0;
    AresLog("[Pose] apres la pose: etat pose=%d", (int)bBombPlanted);
    SpawnPlantedBomb(GameMode);

    AShooterCharacter* Character = Planted.Character;
    UAresInventory* Inventory = Character->Inventory;
    if (Inventory && !Character->bActorIsBeingDestroyed)
    {
        AAresEquippable* Spike = nullptr;
        for (UItemSlot* Slot : Inventory->ItemSlots)
        {
            if (!Slot || !Slot->Contents || Slot->Contents != Planted.Spike)
                continue;
            Spike = Planted.Spike;
            Slot->Contents = nullptr;
            Slot->OnRep_Contents();
        }
        if (Spike)
        {
            Inventory->OnRep_ItemSlots();
            Character->OnInventoryItemsChanged();
            UItemSlot* MeleeSlot = Inventory->ItemSlots[(uint8)EAresItemSlot::Melee];
            AAresEquippable* Melee = MeleeSlot && MeleeSlot->Contents ? MeleeSlot->Contents->Cast<AAresEquippable>() : nullptr;
            Replaced.push_back({ Planted.PC, Character, Spike, Melee, GetTickCount64(), 0 });
            AresLog("[Pose] spike retire de l'inventaire par le GS");
        }
    }

    UBaseGameStateComponent* State = GetRoundState();
    if (bBombPlanted || !State || State->GamePhase != EAresGamePhase::InRound)
        return;
    for (auto& Pair : GameMode->StateMachine->States)
    {
        UBaseGameStateComponent* Next = Pair.Key() ? Pair.Key()->Cast<UBaseGameStateComponent>() : nullptr;
        if (!Next || Next == State || Next->GetName().find("BombPlanted") == std::string::npos)
            continue;
        AresLog("[Pose] passage force a %s", Next->GetName().c_str());
        GoToState(State, Next);
        return;
    }
}

static void TickPlant(AShooterGameMode* GameMode, AShooterGameState* GameState)
{
    const uint64 Now = GetTickCount64();
    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    auto IsPresent = [&](const FPlant& Entry) {
        return std::any_of(Players.begin(), Players.end(), [&](AShooterPlayerController* PC) { return PC == Entry.PC && PC->CachedShooterCharacter == Entry.Character; });
    };

    if (PlantedCheckAt && Now >= PlantedCheckAt)
    {
        if (!Planted.PC || IsPresent(Planted)) // sans PC : pose par un bot
            CheckPlanted(GameMode);
        PlantedCheckAt = 0;
    }

    const bool bAllowed = GameState->Phase == EAresGamePhase::InRound && !bBombPlanted && !PlantedCheckAt;
    if (!Plant.Start)
    {
        if (bAllowed)
            StartPlant(GameState);
        return;
    }
    if (!IsPresent(Plant)) // joueur parti : ses objets n'existent plus
    {
        Plant = FPlant();
        PlantMachine = nullptr;
        return;
    }

    const char* Reason = !bAllowed ? "manche finie" : !WantsPlant(Plant.Character, Plant.Spike) ? "touche relachee" : Plant.Character->GetHealth() <= 0.f || IsPlayerDead(Plant.PC) ? "mort" : !IsInside(Plant.Site, Plant.User) ? "sorti du site" : nullptr;
    if (Reason)
    {
        AresLog("[Pose] annulee apres %llu ms: %s", Now - Plant.Start, Reason);
        const FPlant Ended = Plant;
        Plant = FPlant();
        SetUsing(Ended.User, nullptr, EUseFinishType::Cancel, -1.f);
        struct { UInteractableUserComponent* User; EUsableCancelReason Reason; } Params{ Ended.User, EUsableCancelReason::Cancelled };
        Broadcast(&Ended.Site->OnUseCanceled, &Params);
        return;
    }
    if (Now - Plant.Start < Plant.Length)
        return;

    AresLog("[Pose] spike pose apres %llu ms", Now - Plant.Start);
    AddUltimatePoint(Plant.PC, "pose");
    Planted = Plant;
    PlantedCheckAt = Now + 100;
    Plant = FPlant();
    PlantMachine = nullptr;
    SetUsing(Planted.User, nullptr, EUseFinishType::Complete, -1.f);
    Broadcast(&Planted.Site->OnUseSuccessful, &Planted.User);
}

static void ClearDropped() // armes lachees et spike pose de la manche precedente
{
    for (FGroundItem& Entry : GroundItems)
        if (!IsSpike(Entry.Item) && !Entry.Item->bActorIsBeingDestroyed) // les spikes suivent, dans ClearGround
            Entry.Item->K2_DestroyActor();
    GroundItems.clear();
    if (AActor* Bomb = FindPlantedBomb())
        Bomb->K2_DestroyActor();
}

static int SpikeChecks = 0;
static void CheckSpike();
static void TickSpikePickup(AShooterGameState* GameState);

#include "Bots.inl"
#include "Extras.inl"
#include "ShopClient.inl"
#include "Abilities.inl"

static void ScheduleBots() { SpawnBotsAt = GetTickCount64() + 1500; }

void TickAgentChoice(); // ShooterGameMode.cpp

void PrewarmMatchAssets(AShooterGameState* GameState)
{
    if (!GameState) return;
    LoadShopGuns(GameState);
    GetSidearmClass();
    GetBotWeaponClass();
    const int botCount = WantedBots();
    for (int i = 0; i < botCount; ++i)
    {
        UClass* PawnClass = nullptr;
        FGuid AgentGuid{};
        ResolveBotAgent(i, PawnClass, AgentGuid);
    }
    AresLog("[Nihon] Prewarmed shop weapons and %d bot agents before match join", botCount);
}

void Nihon_GiveMaxResourcesNow()
{
    for (AShooterPlayerController* PC : GetPlayers())
    {
        if (!PC) continue;
        SetMoney(PC, kMaxMoney);
        FillAbilities(PC);
        for (int u = 0; u < 8; ++u)
            AddUltimatePoint(PC, "practice");
    }
}

static void TickLobbyHost(); // AgentSelect.inl
void TickMatchFlow() // NetDriver.cpp, une fois par image
{
    TickLobbyHost();
    AShooterGameMode* GameMode = GetGameMode();
    AShooterGameState* GameState = GetGameState();
    if (!GameMode || !GameState || !GameMode->StateMachine)
        return;
    const double Start = ScanClock();
    static uint64 LastPracticeTick = 0;
    const uint64 PracticeNow = GetTickCount64();
    if (PracticeNow - LastPracticeTick >= 500)
    {
        LastPracticeTick = PracticeNow;
        const bool infCred = Nihon_IsInfiniteCredits();
        const bool infAbil = Nihon_IsInfiniteAbilities();
        if (infCred || infAbil)
        {
            for (AShooterPlayerController* PC : GetPlayers())
            {
                if (!PC) continue;
                if (infCred && GetMoney(PC) < kMaxMoney)
                    SetMoney(PC, kMaxMoney);
                if (infAbil)
                {
                    FillAbilities(PC);
                    AddUltimatePoint(PC, "practice");
                }
            }
        }
    }
    if (AnnounceAt && GetTickCount64() >= AnnounceAt)
        AnnouncePhase(EAresGamePhase::RoundEnding);
    TickAgentChoice();
    TickRounds(GameMode, GameState);
    WelcomeLatePlayers(GameState);
    for (AShooterPlayerController* PC : GetPlayers())
    {
        AllowInputs(PC);
        ClaimItems(PC->CachedShooterCharacter);
        TickTeleport(PC);
        ShareHeldItem(PC);
    }
    TickPlant(GameMode, GameState);
    TickPendingEffects();
    TickBots();
    TickDropKeys();
    TickThrown();
    TickGroundWeapons();
    if (!PlantedCheckAt)
        TickSpikePickup(GameState);
    TickReplacedItems();
    TickDaggers();
    TickUltimates();
    TickSignatures();
    TickDoors();
    TickPlantHold();
    TickAbilities();

    static uint64 LastSpike = 0;
    if (SpikeChecks > 0 && GetTickCount64() - LastSpike > 1000)
    {
        LastSpike = GetTickCount64();
        --SpikeChecks;
        CheckSpike();
    }
    TickPerf(Start);
}

// ---------------------------------------------------------------------------
// Crochets
// ---------------------------------------------------------------------------
// Spike sous la carte : au debut de la manche, on cherche le sol a son aplomb et on
// l'y pose, des deux cotes. La hauteur de reference est celle d'un joueur au depart.
static bool GetHeightHint(const FVector& Near, FSpawnPoint& Out)
{
    if (GetGameMode())
    {
        float Best = 0.f;
        bool bFound = false;
        for (auto& Pair : SpawnPoints)
        {
            const float Distance = fabsf(Pair.second.Location.X - Near.X) + fabsf(Pair.second.Location.Y - Near.Y);
            if (bFound && Distance >= Best)
                continue;
            bFound = true;
            Best = Distance;
            Out = Pair.second;
        }
        return bFound;
    }
    APlayerController* PC = UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0);
    if (!PC || !PC->Pawn)
        return false;
    Out.Location = PC->Pawn->K2_GetActorLocation();
    Out.Rotation = PC->Pawn->K2_GetActorRotation();
    return true;
}

static bool FindFloor(FVector From, AActor* IgnoreA, AActor* IgnoreB, FVector& Out)
{
    TArray<AActor*> Ignored;
    if (IgnoreA)
        Ignored.Add(IgnoreA);
    if (IgnoreB)
        Ignored.Add(IgnoreB);
    const FVector Start(From.X, From.Y, From.Z + 100.f), End(From.X, From.Y, From.Z - 800.f);
    FHitResult Hit{};
    if (!UKismetSystemLibrary::LineTraceSingle(UWorld::GetWorld(), Start, End, ETraceTypeQuery::TraceTypeQuery1, false, Ignored, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f))
        return false;
    Out = FVector(Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z);
    return true;
}

static bool IsSpike(AAresEquippable* Item)
{
    const std::string Name = Item->GetName();
    return Name.find("BombEquippable") != std::string::npos && Name.find("Default__") != 0 && !Item->bActorIsBeingDestroyed;
}

// Ramassage (serveur) : le support au sol n'est relie a aucun objet, le jeu ne propose
// donc rien. Un attaquant qui marche sur le spike le prend, comme dans le jeu normal.
static void TickSpikePickup(AShooterGameState* GameState)
{
    static uint64 LastTick = 0, LastOwned = 0;
    const uint64 Now = GetTickCount64();
    if (Now - LastTick < 600 || bBombPlanted || (GameState->Phase != EAresGamePhase::RoundStarting && GameState->Phase != EAresGamePhase::InRound))
        return;
    LastTick = Now;

    const std::vector<AShooterPlayerController*> Players = GetPlayers();
    bool bAnyAttackerHasSpike = false;
    for (AShooterPlayerController* PC : Players) // un defenseur ne garde pas le spike (changement de camp)
    {
        AShooterCharacter* Character = PC->CachedShooterCharacter;
        UItemSlot* Slot = Character->Inventory ? Character->Inventory->ItemSlots[(uint8)EAresItemSlot::Level] : nullptr;
        AAresEquippable* Held = Slot && Slot->Contents ? Slot->Contents->Cast<AAresEquippable>() : nullptr;
        if (!Held || !IsSpike(Held))
            continue;
        if (GetPlayerRole(GameState, PC) == EAresTeamRole::Attacker)
        {
            bAnyAttackerHasSpike = true;
            LastOwned = Now;
            continue;
        }
        bool bOther = false;
        for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
            bOther |= Item != Held && IsSpike(Item) && !IsLeaving(Item);
        if (!bOther || Character->Inventory->CurrentEquippable == Held)
            continue;
        const bool bRemoved = RemoveFromSlots(Character, Held);
        AresLog("[Spike] retire a un defenseur: %d", (int)bRemoved);
        if (bRemoved)
            Held->K2_DestroyActor();
        return;
    }
    if (bAnyAttackerHasSpike)
        return;
    for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
    {
        if (!IsSpike(Item) || IsLeaving(Item))
            continue;
        bool bCarried = Item->Owner && Item->Owner->IsA(AShooterCharacter::StaticClass());
        for (AShooterPlayerController* PC : Players)
            bCarried |= PC->CachedShooterCharacter->Inventory && OwnsItem(PC->CachedShooterCharacter, Item);
        if (bCarried)
        {
            LastOwned = Now;
            continue;
        }
        if (LastOwned && Now - LastOwned < 1500) // vient d'etre lache
        {
            SpikeChecks = max(SpikeChecks, 3);
            continue;
        }

        const FVector At = Item->K2_GetActorLocation();
        for (AShooterPlayerController* PC : Players)
        {
            AShooterCharacter* Character = PC->CachedShooterCharacter;
            UAresInventory* Inventory = Character->Inventory;
            const FVector Feet = Character->K2_GetActorLocation();
            const float X = Feet.X - At.X, Y = Feet.Y - At.Y;
            if (!Inventory || X * X + Y * Y > 130.f * 130.f || fabsf(Feet.Z - At.Z) > 250.f || Character->GetHealth() <= 0.f || IsPlayerDead(PC) || GetPlayerRole(GameState, PC) != EAresTeamRole::Attacker)
                continue;
            UItemSlot* Slot = Inventory->ItemSlots[(uint8)EAresItemSlot::Level];
            if (!Slot || Slot->Contents)
                continue;
            bool bJustDropped = false;
            for (FGroundItem& Entry : GroundItems)
                bJustDropped |= Entry.Item == Item && Entry.Dropper == PC && !Entry.bLeft;
            if (bJustDropped && !PressedUse(PC))
                continue;

            // Le code qui range un objet existant dans l'inventaire est vide dans cet exe.
            // On donne donc un spike neuf, comme pour une arme achetee, et on retire l'autre.
            TSubclassOf<AAresEquippable> SpikeClass = Item->Class;
            AAresEquippable* Carried = Inventory->AuthCreateAndAddEquippable(SpikeClass);
            if (!Carried)
            {
                AresLog("[Spike] ramassage: creation ECHOUEE");
                LastOwned = Now;
                break;
            }
            ClaimItems(Character);
            Replaced.push_back({ PC, Character, nullptr, Carried, Now, 0 }); // previent le client
            int Supports = 0;
            for (AAresOnGroundEquippable* Ground : GetObjectsOfClass<AAresOnGroundEquippable>())
            {
                if (Ground->GetName().find("Default__") == 0 || Ground->bActorIsBeingDestroyed || (Ground->MyEquippable && Ground->MyEquippable != Item))
                    continue;
                Ground->MyEquippable = nullptr; // sa destruction ne doit pas emporter le spike
                Ground->K2_DestroyActor();
                ++Supports;
            }
            ForgetGroundItem(Item);
            Item->K2_DestroyActor();
            LastOwned = Now;
            AresLog("[Spike] ramasse par %s: %s, supports retires=%d", Character->GetName().c_str(), Carried->GetName().c_str(), Supports);
            return;
        }
    }
}

static void CheckSpike()
{
    const bool bServer = GetGameMode() != nullptr;
    std::vector<AAresOnGroundEquippable*> Grounds = GetObjectsOfClass<AAresOnGroundEquippable>();
    int Found = 0;
    for (AAresEquippable* Item : GetObjectsOfClass<AAresEquippable>())
    {
        const std::string Name = Item->GetName();
        if (Name.find("BombEquippable") == std::string::npos || Name.find("Default__") == 0 || Item->bActorIsBeingDestroyed)
            continue;
        ++Found;
        if (Item->Owner && Item->Owner->IsA(AShooterCharacter::StaticClass()))
            continue; // ramasse

        AAresOnGroundEquippable* Ground = nullptr;
        for (AAresOnGroundEquippable* Entry : Grounds)
            if (Entry->GetName().find("Default__") != 0 && !Entry->bActorIsBeingDestroyed && Entry->MyEquippable == Item)
                Ground = Entry;

        USkeletalMeshComponent* Mesh = Item->Mesh3P;
        const FVector ItemAt = Item->K2_GetActorLocation();
        const FVector GroundAt = Ground ? Ground->K2_GetActorLocation() : ItemAt;
        const FVector MeshAt = Mesh ? Mesh->K2_GetComponentLocation() : ItemAt;

        FVector From = GroundAt;
        FSpawnPoint Hint;
        if (GetHeightHint(From, Hint))
        {
            // Loin du joueur, sa hauteur ne dit rien du sol : le spike garde la sienne.
            const bool bNear = fabsf(Hint.Location.X - From.X) + fabsf(Hint.Location.Y - From.Y) < 4000.f;
            if (bNear && From.Z < Hint.Location.Z - 200.f)
                From.Z = Hint.Location.Z;
        }

        FVector Floor;
        const bool bFloor = FindFloor(From, Item, Ground, Floor);
        const bool bLow = bFloor && (GroundAt.Z < Floor.Z - 40.f || ItemAt.Z < Floor.Z - 40.f || MeshAt.Z < Floor.Z - 60.f);
        const bool bHidden = Mesh && (!Mesh->IsVisible() || Item->bHidden || Mesh->bHiddenInGame || (Ground && Ground->bHidden));
        AresLog("[Spike] support=%s (%.0f %.0f %.0f) objet=(%.0f %.0f %.0f) maillage=%s (%.0f %.0f %.0f) sol=%s %.0f cache=%d%s", NameOf(Ground).c_str(), GroundAt.X, GroundAt.Y, GroundAt.Z, ItemAt.X, ItemAt.Y, ItemAt.Z,
            Mesh ? NameOf(Mesh->SkeletalMesh).c_str() : "None", MeshAt.X, MeshAt.Y, MeshAt.Z, bFloor ? "oui" : "non", bFloor ? Floor.Z : 0.f, (int)bHidden, bLow ? " -> remonte" : "");

        if (bLow)
        {
            const FVector Target(Floor.X, Floor.Y, Floor.Z + 10.f);
            if (Mesh)
                Mesh->SetSimulatePhysics(false); // sinon il retombe a travers le sol
            if (Ground)
            {
                if (Ground->Collision)
                    Ground->Collision->SetSimulatePhysics(false);
                Ground->K2_SetActorLocation(Target, false, nullptr, true);
            }
            Item->K2_SetActorLocation(Target, false, nullptr, true);
            if (Mesh)
            {
                const FVector Now = Mesh->K2_GetComponentLocation();
                if (fabsf(Now.X - Target.X) + fabsf(Now.Y - Target.Y) + fabsf(Now.Z - Target.Z) > 100.f)
                    Mesh->K2_SetWorldLocation(Target, false, nullptr, true);
            }
            if (bServer)
            {
                Item->SetReplicateMovement(true);
                Item->ForceNetUpdate();
                if (Ground)
                {
                    Ground->SetReplicateMovement(true);
                    Ground->ForceNetUpdate();
                }
            }
        }
        if (!bServer && bHidden)
        {
            if (Ground)
                Ground->SetActorHiddenInGame(false);
            Item->SetActorHiddenInGame(false);
            Mesh->SetHiddenInGame(false, true);
            Mesh->SetVisibility(true, true);
            HideShapes(Item);
            if (Ground)
                HideShapes(Ground);
        }
    }
    if (!Found)
        AresLog("[Spike] aucun spike pour l'instant");
}
// Client : retour au depart demande par le serveur. La fonction du jeu peut refuser
// l'endroit ; on place donc le personnage nous-memes et on le verifie 300 ms.
static FVector TeleportTarget;
static uint64 TeleportUntil = 0;

// A chaque image, le client repart de la fin de son dernier deplacement memorise (et
// l'affiche entre les deux derniers) : sans les corriger, il annule la teleportation.
static void MoveSavedPlace(APawn* Pawn)
{
    ACharacter* Character = Pawn->Cast<ACharacter>();
    const __int64 Movement = Character ? __int64(Character->CharacterMovement) : 0;
    const __int64 Data = Movement ? *(__int64*)(Movement + 0x560) : 0;
    if (!Data || *(__int64*)Data != __int64(ImageBase) + 0x4B1B178) // pas les donnees du joueur local
        return;
    int Moves = 0;
    for (const int Offset : { 0x9D8, 0x9E8 }) // dernier deplacement, avant-dernier
        if (const __int64 Move = *(__int64*)(Data + Offset))
        {
            *(FVector*)(Move + 0x184) = TeleportTarget;
            *(FVector*)(Move + 0x19C) = FVector(0.f, 0.f, 0.f); // vitesse
            ++Moves;
        }
    *(uint8*)(Data + 0x9D0) = 0; // rien a remettre en place a la prochaine image
    AresLog("[Depart] client: position memorisee corrigee (%d)", Moves);
}

static void PlacePawn(APawn* Pawn, const char* When)
{
    const FVector Old = Pawn->K2_GetActorLocation();
    if (fabsf(Old.X - TeleportTarget.X) + fabsf(Old.Y - TeleportTarget.Y) + fabsf(Old.Z - TeleportTarget.Z) < 600.f)
        return;
    MoveSavedPlace(Pawn);
    const bool bMoved = Pawn->K2_SetActorLocation(TeleportTarget, false, nullptr, true);
    if (ACharacter* Character = Pawn->Cast<ACharacter>())
        if (Character->CharacterMovement)
            Character->CharacterMovement->StopMovementImmediately();
    AresLog("[Depart] client place %s: (%.0f %.0f %.0f) -> (%.0f %.0f %.0f) %s", When, Old.X, Old.Y, Old.Z, TeleportTarget.X, TeleportTarget.Y, TeleportTarget.Z, bMoved ? "ok" : "REFUSE");
}

void OnClientSetLocation(UObject* Object, const void* Params) // Launch.cpp
{
    AController* Controller = Object ? Object->Cast<AController>() : nullptr;
    if (!Controller || !Controller->Pawn || !Params)
        return;
    struct FParms { FVector NewLocation; FRotator NewRotation; };
    const FParms& Parms = *(const FParms*)Params;
    TeleportTarget = Parms.NewLocation;
    TeleportUntil = GetTickCount64() + 300;
    Controller->SetControlRotation(Parms.NewRotation);
    MoveSavedPlace(Controller->Pawn); // meme si le jeu vient de le deplacer
    PlacePawn(Controller->Pawn, "a la demande");
}

// Client : gagnant de la manche. Le message du serveur suffit ; la liste des resultats,
// repliquee, sert de secours.
static uint64 BannerAt = 0;
static bool bBannerWon = false;
static uint64 NativeAt = 0;         // heure de l'annonce d'origine
static bool bNativeFailed = false;  // seulement alors, la DLL dessine la sienne
static std::wstring Notice;         // mi-temps et fin de partie
static uint64 NoticeAt = 0;

static UProperty* FindProperty(UObject* Object, const char* Name)
{
    for (UStruct* Class = Object->Class; Class; Class = Class->Super)
        for (UField* Field = Class->Children; Field; Field = Field->Next)
            if (Field->IsA(UProperty::StaticClass()) && Field->GetName() == Name)
                return (UProperty*)Field;
    return nullptr;
}

static UObject* ReadObject(UObject* Object, const char* Name)
{
    UProperty* Property = FindProperty(Object, Name);
    return Property ? *(UObject**)(__int64(Object) + Property->Offset) : nullptr;
}

// L'annonce du jeu attend un signal de la ceremonie (bShouldDisplayCeremony) que le serveur
// n'envoie plus. On appelle donc directement la fonction de l'ecran qui la fabrique.
static void ShowNativeAnnouncementUnsafe()
{
    bNativeFailed = true;
    AShooterGameState* GameState = UWorld::GetWorld()->GameState->Cast<AShooterGameState>();
    AAresCeremony* Ceremony = GameState ? GameState->ChosenCeremonyForRound : nullptr;
    if (!Ceremony)
        for (AAresCeremony* Candidate : GetObjectsOfClass<AAresCeremony>())
            if (Candidate->GetName().find("DefaultCeremony") == 0)
                Ceremony = Candidate;

    UObject* Widget = nullptr;
    for (int i = 0; i < UObject::GObjects->Num(); i++)
    {
        UObject* Object = BasicFilesImpleUtils::GetObjectByIndex(i);
        if (Object && Object->Class && Object->Class->GetName() == "AnnouncementHUDElement_C" && Object->GetName().find("Default__") != 0 && ReadObject(Object, "HUDModel"))
            Widget = Object;
    }
    UFunction* Function = Widget ? Widget->Class->FindFunction("EndOfRoundCeremony") : nullptr;
    if (!Function || !Ceremony)
    {
        AresLog("[Annonce] annonce du jeu impossible: ecran=%s fonction=%s ceremonie=%s", NameOf(Widget).c_str(), NameOf(Function).c_str(), NameOf(Ceremony).c_str());
        return;
    }
    UObject* Current = ReadObject(Widget, "CurrentAnnouncement");
    if (!Current || Current->GetName().find("Ceremony") == std::string::npos)
    {
        static uint8 Parms[0x1000];
        memset(Parms, 0, sizeof(Parms));
        *(AAresCeremony**)Parms = Ceremony;
        Widget->ProcessEvent(Function, Parms);
        Current = ReadObject(Widget, "CurrentAnnouncement");
    }
    bNativeFailed = !Current || Current->GetName().find("Ceremony") == std::string::npos;
    AresLog("[Annonce] annonce du jeu %s: %s, manche=%d resultats=%d", bNativeFailed ? "ECHEC" : "affichee", NameOf(Current).c_str(), GameState->RoundNumber, GameState->RoundResults.Num());
}

static void ShowNotice(const std::wstring& Text)
{
    Notice = Text;
    NoticeAt = GetTickCount64();
}

static void TickAnnouncements(AShooterGameState* GameState)
{
    if (NativeAt && GetTickCount64() >= NativeAt)
    {
        NativeAt = 0;
        if (!RunGuarded(ShowNativeAnnouncementUnsafe))
            AresLog("[Annonce] ERREUR dans l'annonce du jeu");

        APlayerController* Local = UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0);
        AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
        UBombTeamComponent* Mine = PC ? GetPlayerTeam(PC) : nullptr;
        int Ours = 0, Theirs = 0;
        for (FAresTeamInfo& Info : GameState->TeamComponents)
        {
            UBombTeamComponent* Team = Info.Team ? Info.Team->Cast<UBombTeamComponent>() : nullptr;
            (Team && Mine && Team->Team == Mine->Team ? Ours : Theirs) = Info.Wins;
        }
        if (max(Ours, Theirs) >= kWinsNeeded)
            ShowNotice((Ours > Theirs ? L"VICTOIRE  " : L"D\u00C9FAITE  ") + std::to_wstring(Ours) + L" - " + std::to_wstring(Theirs));
    }

    static uint64 Last = 0;
    static int Role = -1;
    if (GetTickCount64() - Last < 500)
        return;
    Last = GetTickCount64();
    APlayerController* Local = UGameplayStatics::GetPlayerController(UWorld::GetWorld(), 0);
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    if (!PC || !GetPlayerTeam(PC) || GameState->TeamComponents.Num() < 2)
        return;
    const int Now = (int)GetPlayerRole(GameState, PC);
    if (Role >= 0 && Now != Role)
    {
        ShowNotice(Now == (int)EAresTeamRole::Defender ? L"CHANGEMENT DE CAMP : D\u00C9FENSE" : L"CHANGEMENT DE CAMP : ATTAQUE");
        AresLog("[Partie] nouveau camp vu par le client: %s", RoleName((EAresTeamRole)Now));
    }
    Role = Now;
}

static void ShowWinner(UBaseTeamComponent* Winner, const char* Source)
{
    UWorld* World = UWorld::GetWorld();
    AShooterGameState* GameState = World && World->GameState ? World->GameState->Cast<AShooterGameState>() : nullptr;
    APlayerController* Local = World ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    if (!GameState || !PC || !Winner || (BannerAt && GetTickCount64() - BannerAt < 8000)) // deja affiche
        return;
    UBombTeamComponent* Mine = GetPlayerTeam(PC);
    UBombTeamComponent* Team = Winner->Cast<UBombTeamComponent>();
    GameState->WinnerOfLastRound = Winner; // lu par l'annonce du jeu
    bBannerWon = Mine && Team && Mine->Team == Team->Team;
    BannerAt = GetTickCount64();
    NativeAt = BannerAt + 350; // le resultat et la ceremonie arrivent a part
    bNativeFailed = false;
    AresLog("[Annonce] manche %s (%s)", bBannerWon ? "gagnee" : "perdue", Source);
}

void OnClientWinner(const void* Params) { ShowWinner(*(UBaseTeamComponent**)Params, "message"); } // Launch.cpp

static void CheckRoundResults(AShooterGameState* GameState)
{
    static AShooterGameState* Known = nullptr;
    static int Count = 0;
    const int Now = GameState->RoundResults.Num();
    if (Known == GameState && Now > Count)
    {
        const FName Name = GameState->RoundResults[Now - 1].WinningTeam;
        for (FAresTeamInfo& Info : GameState->TeamComponents)
            if (Info.Team && Info.Team->GetTeamName() == Name)
                ShowWinner(Info.Team, "resultats");
        AresLog("[Annonce] resultats recus: %d, ceremonie=%s", Now, NameOf(GameState->ChosenCeremonyForRound).c_str());
    }
    if (Known == GameState && Now < Count) // nouvelle partie
        Tallies.clear();
    Known = GameState;
    Count = Now;
}

static void DrawCentered(AHUD* Hud, const wchar_t* Text, UFont* Font, float Y, float Height, FLinearColor Color)
{
    float Width = 0.f, Tall = 0.f;
    Hud->GetTextSize(FString(Text), &Width, &Tall, Font, 1.f);
    if (Tall < 1.f)
        return;
    const float Scale = Height / Tall, X = (Hud->Canvas->SizeX - Width * Scale) * 0.5f;
    FLinearColor Shadow{};
    Shadow.A = Color.A * 0.7f;
    Hud->DrawText(FString(Text), Shadow, X + 2.f, Y + 2.f, Font, Scale, false);
    Hud->DrawText(FString(Text), Color, X, Y, Font, Scale, false);
}

#include <atomic>
std::wstring ServerAddress(); // Launch.cpp
#include "Ranked.inl"
#include "AgentSelect.inl"
#include "MainMenu.inl"

void DrawRoundBanner(UObject* Object) // Launch.cpp, pendant le dessin du HUD
{
    AShooterHUD* Hud = Object ? Object->Cast<AShooterHUD>() : nullptr;
    if (!Hud || !Hud->Canvas)
        return;
    DrawAgentMenu(Hud);
    DrawRanked(Hud, Hud->EndOfRoundFont ? Hud->EndOfRoundFont : Hud->BigFont);
    if (NoticeAt && GetTickCount64() - NoticeAt < 5000)
    {
        FLinearColor Color{};
        Color.R = Color.G = Color.B = Color.A = 1.f;
        const float Size = Hud->Canvas->SizeY / 1080.f;
        DrawCentered(Hud, Notice.c_str(), Hud->EndOfRoundFont ? Hud->EndOfRoundFont : Hud->BigFont, 430.f * Size, 54.f * Size, Color);
    }
    const uint64 Age = GetTickCount64() - BannerAt;
    if (!bNativeFailed || !BannerAt || Age >= 5500)
        return;
    const float Alpha = Age < 250 ? Age / 250.f : Age > 5000 ? (5500 - Age) / 500.f : 1.f;
    const float Unit = Hud->Canvas->SizeY / 1080.f, Y = 250.f * Unit, Wide = 760.f * Unit, X = (Hud->Canvas->SizeX - Wide) * 0.5f;
    FLinearColor Back{}, Color{}, White{};
    Back.A = 0.55f * Alpha;
    Color.R = bBannerWon ? 0.1f : 1.f;
    Color.G = bBannerWon ? 0.85f : 0.12f;
    Color.B = bBannerWon ? 0.65f : 0.15f;
    White.R = White.G = White.B = 1.f;
    Color.A = White.A = Alpha;
    Hud->DrawRect(Back, X, Y, Wide, 130.f * Unit);
    Hud->DrawRect(Color, X, Y, Wide, 5.f * Unit);

    UFont* Font = Hud->EndOfRoundFont ? Hud->EndOfRoundFont : Hud->BigFont;
    DrawCentered(Hud, bBannerWon ? L"MANCHE GAGN\u00C9E" : L"MANCHE PERDUE", Font, Y + 18.f * Unit, 66.f * Unit, Color);
    AShooterGameState* GameState = UWorld::GetWorld()->GameState ? UWorld::GetWorld()->GameState->Cast<AShooterGameState>() : nullptr;
    if (GameState && GameState->RoundResults.Num() > 0)
    {
        static const wchar_t* Reasons[] = { L"\u00C9limination", L"Spike d\u00E9samorc\u00E9", L"Explosion du spike", L"Temps \u00E9coul\u00E9" };
        const uint8 Reason = (uint8)GameState->RoundResults[GameState->RoundResults.Num() - 1].RoundResult;
        if (Reason < 4)
            DrawCentered(Hud, Reasons[Reason], Font, Y + 88.f * Unit, 28.f * Unit, White);
    }
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        AresLog("[Annonce] banniere dessinee sur %s, police=%s", Hud->GetName().c_str(), NameOf(Font).c_str());
    }
}

static void ClientChecks()
{
    UWorld* World = UWorld::GetWorld();
    if (!World)
        return;
    if (GetTickCount64() < TeleportUntil)
    {
        APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0);
        if (PC && PC->Pawn)
            PlacePawn(PC->Pawn, "de nouveau");
    }

    static int LastActive = -1;
    AShooterGameState* GameState = World->GameState ? World->GameState->Cast<AShooterGameState>() : nullptr;
    if (GameState)
    {
        CheckRoundResults(GameState);
        TickAnnouncements(GameState);
        ClientRanked();
    }
    if (GameState && LastActive != (int)GameState->GameInfo.bGameplayActive)
    {
        LastActive = GameState->GameInfo.bGameplayActive;
        static int Lines = 0;
        if (Lines++ < 40)
            AresLog("[Sorts] partie active (client): %d, debut=%.1f fin=%.1f", LastActive, GameState->GameInfo.AuthGameplayStartTimestamp, GameState->GameInfo.AuthGameplayEndTimestamp);
    }
}

static void (*ClientTickFlushOG)(UNetDriver* Driver, float DeltaTime);
static void ClientTickFlush(UNetDriver* Driver, float DeltaTime)
{
    static uint64 Last = 0;
    const double Start = ScanClock();
    const uint64 Now = GetTickCount64();
    if (SpikeChecks > 0 && Now - Last > 1500)
    {
        Last = Now;
        --SpikeChecks;
        CheckSpike();
    }
    ClientAgentSelect();
    ClientChecks();
    ShowGroundWeapons();
    ClientCharacters();
    ClientSelf();
    ClientShop();
    ClientShield();
    ClientSage();
    ClientRaze();
    ClientReport();
    ClientThrown();
    ClientStride();
    ClientViper();
    ClientKilljoy();
    ClientSarge();
    ClientFires();
    ClientProjectiles();
    TickPerf(Start);
    ClientTickFlushOG(Driver, DeltaTime);
}

static void (*SetPhaseOG)(AShooterGameState* GameState, uint8 Phase);
static void SetPhase(AShooterGameState* GameState, uint8 Phase)
{
    AresLog("[Manche] phase annoncee: %d (%s), avant=%d, boutique=%d", Phase, PhaseName((EAresGamePhase)Phase), (int)GameState->Phase, (int)GameState->GameInfo.bIsStoreEnabled);
    SetPhaseOG(GameState, Phase);
    if (Phase == (uint8)EAresGamePhase::InRound)
        SetBarriers(false);
    else if (Phase == (uint8)EAresGamePhase::RoundStarting)
    {
        SetBarriers(true);
        SpikeChecks = 10;
    }
}

void InstallMatchHooks(bool bClient)
{
    Hooking::Hook(ImageBase + 0x1A1FCF0, SetPhase, SetPhaseOG);
    static float (*Unused1)(AShooterGameMode*);
    static float (*Unused2)(AShooterGameMode*);
    if (bClient)
    {
        Hooking::Hook(ImageBase + 0x3704C10, ClientTickFlush, ClientTickFlushOG);
        Hooking::Hook(ImageBase + 0x1CCA3E0, InputMask, InputMaskOG);
        Hooking::Hook(ImageBase + 0x1CD3070, MayMove, MayMoveOG);
        Hooking::Hook(ImageBase + 0x18AA5F0, AnimationTick, AnimationTickOG);
        AresLog("[Jambes] crochet: %s", AnimationTickOG ? "ok" : "ECHEC");
        Hooking::Hook(ImageBase + 0x1CF9520, NativeDeath, NativeDeathOG);
        Hooking::Hook(ImageBase + 0x19794F0, PawnDeath, PawnDeathOG);
        Hooking::Hook(ImageBase + 0x1CF6730, IsFirstPerson, IsFirstPersonOG);
        AresLog("[Bras] crochet: %s", IsFirstPersonOG ? "ok" : "ECHEC");
        AresLog("[Mort] crochets: %s", NativeDeathOG && PawnDeathOG ? "ok" : "ECHEC");
        AresLog("[Joueur] crochets des touches: %s", InputMaskOG && MayMoveOG ? "ok" : "ECHEC");
    }
    else
    {
        Hooking::Hook(ImageBase + 0x185C370, StateEnter, StateEnterOG);
        Hooking::Hook(ImageBase + 0x19D7500, HandleInput, HandleInputOG);
        Hooking::Hook(ImageBase + 0x1904070, PlayContinuous, PlayContinuousOG);
        Hooking::Hook(ImageBase + 0x1905FD0, PlayOneShot, PlayOneShotOG);
        Hooking::Hook(ImageBase + 0x190CAB0, StopEffectA, StopEffectAOG);
        Hooking::Hook(ImageBase + 0x190D2D0, StopEffectB, StopEffectBOG);
        AresLog("[Effet] crochets: %s", PlayContinuousOG && PlayOneShotOG && StopEffectAOG && StopEffectBOG ? "ok" : "ECHEC");
        // Ces deux fonctions ont perdu leur code : elles lisaient l'adresse 0.
        Hooking::Hook(ImageBase + 0x19FFC00, GetPhaseRemainingTime, Unused1);
        Hooking::Hook(ImageBase + 0x19FFBE0, GetPhaseElapsedTime, Unused2);
    }
    AresLog("[Manche] crochets (%s): %s", bClient ? "client" : "serveur", SetPhaseOG && (bClient ? ClientTickFlushOG != nullptr : (StateEnterOG && HandleInputOG && Unused1 && Unused2)) ? "ok" : "ECHEC");
}

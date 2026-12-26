// Inclus par MatchFlow.cpp, cote client. La boutique ne reconnait une arme que si elle porte
// un UPurchasedItemComponent (sa fiche d'achat, et "achetee cette manche"). Le code serveur
// qui le posait n'existe plus dans cet exe : on le pose ici, sur les objets du joueur.
// Le serveur reste seul juge d'une vente (BoughtThisRound).

static std::unordered_map<UClass*, uint64> AskedItems; // achats demandes : classe -> heure
static std::vector<AAresItem*> SessionItems;           // objets achetes cette manche

void OnClientBuy(UObject* Object, const void* Params)
{
    const FPurchaseParams* Purchase = (const FPurchaseParams*)Params;
    if (Object && Purchase && Purchase->Item)
        AskedItems[Purchase->Item] = GetTickCount64();
}

static void ClientShopUnsafe()
{
    static const uint8 kSlots[] = { (uint8)EAresItemSlot::Primary, (uint8)EAresItemSlot::Secondary, (uint8)EAresItemSlot::Armor };
    static AAresItem* Last[3] = {};
    static uint64 Next = 0, RefreshAgain = 0, NextTry = 0;
    static int Lines = 0;

    const uint64 Now = GetTickCount64();
    if (Now < Next)
        return;
    Next = Now + 50;

    UWorld* World = UWorld::GetWorld();
    AShooterGameState* GameState = World && World->GameState ? World->GameState->Cast<AShooterGameState>() : nullptr;
    APlayerController* Local = World ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    AShooterCharacter* Character = PC && PC->Pawn ? PC->Pawn->Cast<AShooterCharacter>() : nullptr;
    if (!GameState || !Character || !Character->Inventory)
        return;

    bool bChanged = false;
    if (!SessionItems.empty() && (GameState->Phase == EAresGamePhase::RoundEnding || GameState->Phase == EAresGamePhase::GameStarted))
    {
        SessionItems.clear(); // les armes gardees ne se revendent plus
        AskedItems.clear();
        bChanged = true;
    }

    for (int i = 0; i < 3; i++)
    {
        UItemSlot* Slot = Character->Inventory->ItemSlots[kSlots[i]];
        AAresItem* Item = Slot ? Slot->Contents : nullptr;
        if (Item != Last[i])
        {
            SessionItems.erase(std::remove(SessionItems.begin(), SessionItems.end(), Last[i]), SessionItems.end());
            Last[i] = Item;
            bChanged = true;
            auto Asked = Item ? AskedItems.find(Item->Class) : AskedItems.end();
            if (Asked != AskedItems.end())
            {
                if (Now - Asked->second < 5000)
                    SessionItems.push_back(Item);
                AskedItems.erase(Asked);
            }
        }
        if (!Item || Item->bActorIsBeingDestroyed)
            continue;

        UActorComponent* Found = Item->GetComponentByClass(UPurchasedItemComponent::StaticClass());
        UPurchasedItemComponent* Mark = Found ? Found->Cast<UPurchasedItemComponent>() : nullptr;
        if (!Mark)
        {
            if (!bChanged && Now < NextTry)
                continue; // deja essaye pour cet objet
            NextTry = Now + 2000;
            UAresPurchasableEquippable* Purchasable = FindPurchasable(GameState, Item->Class);
            UObject* New = Purchasable ? UGameplayStatics::SpawnObject(UPurchasedItemComponent::StaticClass(), Item) : nullptr;
            Mark = New ? New->Cast<UPurchasedItemComponent>() : nullptr;
            if (Mark)
            {
                bChanged = true;
                Mark->Purchaseable = Purchasable;
                Item->BlueprintCreatedComponents.Add(Mark); // sinon le ramasse-miettes l'enleve
            }
            if (Lines++ < 60)
                AresLog("[Boutique] client: fiche posee sur %s: %s", Item->GetName().c_str(), !Purchasable ? "article inconnu" : Mark && Item->GetComponentByClass(UPurchasedItemComponent::StaticClass()) == Mark ? "ok" : "ECHEC");
            if (!Mark)
                continue;
        }
        if (!Mark->Purchaseable)
        {
            Mark->Purchaseable = FindPurchasable(GameState, Item->Class);
            bChanged = true;
        }
        const bool bSession = std::find(SessionItems.begin(), SessionItems.end(), Item) != SessionItems.end();
        if (Mark->bIsCurrentSessionPurchase != bSession)
        {
            Mark->bIsCurrentSessionPurchase = bSession;
            bChanged = true;
        }
    }

    // Le jeu calcule "possede" et "revendable" quand il rafraichit ses fiches : on le relance,
    // et une fois de plus juste apres (l'argent et l'inventaire arrivent separement).
    if (bChanged)
        RefreshAgain = Now + 400;
    else if (!RefreshAgain || Now < RefreshAgain)
        return;
    else
        RefreshAgain = 0;

    AOwnerExclusivePlayerInfo* Info = PC->GetOwnerExclusivePlayerInfo();
    int Count = 0, Owned = 0, Sellable = 0;
    if (Info)
        for (UShopPurchasableModel* Model : GetObjectsOfClass<UShopPurchasableModel>())
        {
            if (Model->PlayerInfo != Info || !Model->Purchasable)
                continue;
            ((void (*)(UShopPurchasableModel*))(ImageBase + 0x1DE1C10))(Model);
            ++Count;
            Owned += Model->bIsOwned;
            Sellable += Model->bCanSell;
        }
    if (Lines++ < 200)
        AresLog("[Boutique] client: %d fiches rafraichies, possedees=%d, revendables=%d", Count, Owned, Sellable);
}

static void ClientShop()
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientShopUnsafe))
    {
        bBroken = true;
        AresLog("[Boutique] ERREUR : fiches des armes coupees");
    }
}

// ---------------------------------------------------------------------------
// Bouclier affiche en bas de l'ecran. Le jeu lit celui porte par l'objet achete, alors que les
// degats sont comptes sur le personnage : on recopie la valeur, puis on redessine l'icone.
// ---------------------------------------------------------------------------
// Une icone cachee au moment ou le panneau est mis en cache ne previent plus personne quand elle
// reapparait : il faut invalider ses parents, jusqu'a la racine de l'ecran.
static UWidget* ParentOf(UWidget* Widget)
{
    if (Widget->Slot && Widget->Slot->Parent)
        return Widget->Slot->Parent;
    UObject* Tree = Widget->Outer; // racine d'un arbre : on remonte au widget qui le possede
    return Tree && Tree->IsA(UWidgetTree::StaticClass()) && Tree->Outer ? Tree->Outer->Cast<UWidget>() : nullptr;
}

static void RefreshParents(UWidget* Widget)
{
    static int Lines = 0;
    const bool bLog = Lines++ < 12;
    int Depth = 0;
    for (UWidget* Up = Widget; Up && Depth < 40; Up = ParentOf(Up), ++Depth)
    {
        if (UFunction* Refresh = Up->Class->FindFunction("InvalidateLayoutAndVolatility"))
            Up->ProcessEvent(Refresh, nullptr);
        if (Up->IsA(URetainerBox::StaticClass()))
            if (UFunction* Render = Up->Class->FindFunction("RequestRender"))
                Up->ProcessEvent(Render, nullptr);
        if (bLog)
            AresLog("[Bouclier]   parent %d: %s (%s) visibilite=%d opacite=%.2f", Depth, Up->GetName().c_str(), Up->Class->GetName().c_str(), (int)Up->Visibility, Up->RenderOpacity);
    }
}

static void RedrawArmor(AShooterCharacter* Character, UAttachedDamageSectionComponent* Worn)
{
    static int Lines = 0;
    for (UUserWidget* Widget : GetObjectsOfClass<UUserWidget>())
    {
        if (Widget->Class->GetName().find("ArmorHUDElement") != 0 || Widget->GetName().find("Default__") == 0)
            continue;
        bool bTemplate = false;
        for (UObject* Outer = Widget->Outer; Outer && !bTemplate; Outer = Outer->Outer)
            bTemplate = Outer->IsA(UClass::StaticClass());
        if (bTemplate)
            continue;
        UFunction* Update = nullptr;
        for (const char* Owner : { "ArmorHUDElement_C", "ArmorHUDElement_Base_C" })
            if (!Update)
                Update = Widget->Class->GetFunction(Owner, "UpdateWidget");
        if (!Update)
            continue;
        Widget->ProcessEvent(Update, nullptr);
        if (Widget->Visibility != ESlateVisibility::SelfHitTestInvisible && Widget->Visibility != ESlateVisibility::Visible)
            continue;
        RefreshParents(Widget);
        if (Lines++ < 120)
            AresLog("[Bouclier] client: %s redessine, objet=%.0f, visibilite=%d", Widget->GetName().c_str(), Worn ? Character->DamageHandler->GetSectionLife(Worn) : -1.f, (int)Widget->Visibility);
    }
}

static void ClientShieldUnsafe()
{
    static uint64 Next = 0, Redraw[4] = {};
    static int LastPhase = -1;
    static AAresItem* LastItem = nullptr;
    static float LastLife = -1.f, LastMax = -1.f;

    const uint64 Now = GetTickCount64();
    if (Now < Next)
        return;
    Next = Now + 100;

    UWorld* World = UWorld::GetWorld();
    APlayerController* Local = World ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterCharacter* Character = Local && Local->Pawn ? Local->Pawn->Cast<AShooterCharacter>() : nullptr;
    if (!Character || !Character->Inventory || !Character->DamageHandler)
        return;

    UDamageSectionComponent* Shield = nullptr;
    for (UDamageSectionComponent* Section : Character->DamageHandler->DamageSections)
        if (Section && Section->Type == EDamageSectionType::Shield && Section->Outer == Character)
            Shield = Section;
    if (!Shield)
        return;

    UItemSlot* Slot = Character->Inventory->ItemSlots[(uint8)EAresItemSlot::Armor];
    AAresItem* Item = Slot ? Slot->Contents : nullptr;
    if (Item && Item->bActorIsBeingDestroyed)
        Item = nullptr;
    UActorComponent* Found = Item ? Item->GetComponentByClass(UAttachedDamageSectionComponent::StaticClass()) : nullptr;
    UAttachedDamageSectionComponent* Worn = Found ? Found->Cast<UAttachedDamageSectionComponent>() : nullptr;
    if (Item && !Item->MyPawn)
        Item->MyPawn = Character;
    if (Worn)
    {
        Worn->Life = Shield->Life;
        if (Shield->MaximumLife > 0.f)
            Worn->MaximumLife = Shield->MaximumLife;
        Worn->bAlive = Shield->Life > 0.f;
    }

    AShooterGameState* GameState = World->GameState ? World->GameState->Cast<AShooterGameState>() : nullptr;
    const int Phase = GameState ? (int)GameState->Phase : -1;
    if (Phase != LastPhase)
    {
        LastPhase = Phase;
        Redraw[1] = Now + 600;
    }
    if (Item != LastItem || Shield->Life != LastLife || Shield->MaximumLife != LastMax)
    {
        static int Lines = 0;
        if (Lines++ < 120)
            AresLog("[Bouclier] client: %s, %.0f/%.0f, valeur de l'objet %s", NameOf(Item).c_str(), Shield->Life, Shield->MaximumLife, Worn ? "recopiee" : "absente");
        LastItem = Item;
        LastLife = Shield->Life;
        LastMax = Shield->MaximumLife;
        Redraw[0] = Now;
        Redraw[1] = Now + 600; // l'objet et ses points arrivent separement
        Redraw[2] = Now + 1500;
        Redraw[3] = Now + 4000;
    }
    for (uint64& At : Redraw)
        if (At && Now >= At)
        {
            At = 0;
            RedrawArmor(Character, Worn);
        }
}

static void ClientShield()
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientShieldUnsafe))
    {
        bBroken = true;
        AresLog("[Bouclier] ERREUR : affichage du bouclier coupe");
    }
}

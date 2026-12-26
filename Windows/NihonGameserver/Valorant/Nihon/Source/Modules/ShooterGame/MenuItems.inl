// Inclus par MenuPages.inl : objets debloques et equipement local.
//
// Tout ce que contiennent les fichiers du jeu est marque comme possede, sur ce serveur prive
// seulement : aucun compte Riot n'est touche. Equiper passe normalement par un service en ligne ;
// on remplace donc ces fonctions par un choix local, garde dans Ares_Equipement.txt.
#include "Equipment.h"

static FEquipment MyChoices;

// Table du jeu vide -> table remplie. Une seule liste de hachage : la recherche marche sans
// connaitre la formule du jeu. 128 elements au plus (au-dela, la memoire a une autre forme).
template <typename K, typename V>
static void BuildTable(void* Map, const std::vector<std::pair<K, V>>& Items)
{
    struct FEntry { K Key; V Value; int32 Next, Bucket; };
    const int Count = (int)min(Items.size(), (size_t)128);
    if (!Count)
        return;
    uint8* Table = (uint8*)Map;
    FEntry* Entries = UC::FMemory::Realloc<FEntry>(nullptr, sizeof(FEntry) * Count, alignof(FEntry));
    memset(Table, 0, 0x50);
    for (int i = 0; i < Count; i++)
    {
        Entries[i] = { Items[i].first, Items[i].second, i - 1, 0 };
        ((uint32*)(Table + 0x10))[i / 32] |= 1u << (i % 32); // case occupee
    }
    *(FEntry**)Table = Entries;
    *(int32*)(Table + 0x08) = *(int32*)(Table + 0x0C) = *(int32*)(Table + 0x28) = Count;
    *(int32*)(Table + 0x2C) = 128;
    *(int32*)(Table + 0x30) = -1;        // aucune case libre
    *(int32*)(Table + 0x38) = Count - 1; // tete de la liste
    *(int32*)(Table + 0x48) = 1;
}

static int OwnedNow = 0;
static void Own(UBaseInventoryModel* Item)
{
    if (!Item || (Item->bIsOwned && Item->bIsEnabled))
        return;
    Item->bIsOwned = Item->bIsEnabled = true;
    ++OwnedNow;
    if (!bMenuShown) // aucun ecran a prevenir
        return;
    Announce(&Item->OnIsOwnedChanged, 0);
    Announce(&Item->OnIsUnlockedChanged, 0);
}

template <typename T>
static void OwnAll(T& Map)
{
    for (auto& Pair : Map)
        Own((UBaseInventoryModel*)Pair.Value());
}

static void OwnEverythingUnsafe()
{
    UInventoryManager* Items = MenuClient()->InventoryManager;
    OwnedNow = 0;
    OwnAll(Items->DataAssetToEquippableSkinMap);
    OwnAll(Items->DataAssetToEquippableSkinLevelMap);
    OwnAll(Items->DataAssetToEquippableSkinChromaMap);
    OwnAll(Items->DataAssetToEquippableAttachmentMap);
    OwnAll(Items->DataAssetToSprayMap);
    OwnAll(Items->DataAssetToSprayLevelMap);
    OwnAll(Items->DataAssetToEquippableCharmMap);
    OwnAll(Items->DataAssetToEquippableCharmLevelMap);
    OwnAll(Items->DataAssetToPlayerCardMap);
    OwnAll(Items->DataAssetToPlayerTitleMap);
    if (OwnedNow)
        AresLog("[Menu] objets debloques: %d", OwnedNow);
}

// ---------------------------------------------------------------------------
// Equiper
// ---------------------------------------------------------------------------
static void MarkEquipped(UBaseInventoryModel* Item, bool bOn)
{
    if (!Item || Item->bIsEquipped == bOn)
        return;
    Item->bIsEquipped = bOn;
    Announce(&Item->OnIsEquippedChanged, 0);
}

static void PutSkin(UEquippableInventoryModel* Weapon, UEquippableSkinInventoryModel* Skin, UEquippableSkinChromaInventoryModel* Chroma)
{
    if (!Weapon || !Skin)
        return;
    for (UEquippableSkinInventoryModel* Other : Weapon->PossibleSkins)
        if (Other && Other != Skin)
            MarkEquipped(Other, false);
    for (UEquippableSkinChromaInventoryModel* Other : Skin->PossibleChromas)
        if (Other && Chroma)
            MarkEquipped(Other, Other == Chroma);
    if (Chroma && Skin->EquippedChroma != Chroma)
    {
        Skin->EquippedChroma = Chroma;
        Announce(&Skin->OnEquippedChromaChanged, 0);
    }
    Weapon->EquippedSkin = Skin;
    MarkEquipped(Skin, true);
    Announce(&Weapon->OnEquippedSkinChanged, 0);
}

static void PutCharm(UEquippableInventoryModel* Weapon, UEquippableCharmInstanceInventoryModel* Charm) // nul : retire
{
    if (!Weapon)
        return;
    UInventoryManager* Items = MenuClient()->InventoryManager;
    if (UEquippableCharmInstanceInventoryModel* Old = Weapon->EquippedCharmInstance; Old && Old != Charm)
    {
        Old->AssignedEquippable = nullptr;
        Announce(&Old->OnAssignedEquippableChanged, 0);
        MarkEquipped(Items->GetEquippableCharmModel(Old->EquippableCharmDataAsset), false);
    }
    Weapon->EquippedCharmInstance = Charm;
    if (Charm)
    {
        for (UEquippableInventoryModel* Other : Items->EquippableModels) // un seul exemplaire de chaque
            if (Other && Other != Weapon && Other->EquippedCharmInstance == Charm)
            {
                Other->EquippedCharmInstance = nullptr;
                MyChoices.erase({ "charm", AssetPath(Other->EquippableDataAsset) });
                Announce(&Other->OnEquippedCharmChanged, 0);
            }
        Charm->AssignedEquippable = Weapon->EquippableDataAsset;
        Announce(&Charm->OnAssignedEquippableChanged, 0);
        MarkEquipped(Items->GetEquippableCharmModel(Charm->EquippableCharmDataAsset), true);
    }
    Announce(&Weapon->OnEquippedCharmChanged, 0);
}

static void PutSpray(USprayEquipSlotInventoryModel* Slot, USprayInventoryModel* Spray) // nul : retire
{
    if (!Slot)
        return;
    USprayInventoryModel* Old = Slot->EquippedSpray;
    Slot->EquippedSpray = Spray;
    bool bElsewhere = false;
    for (auto& Pair : MenuClient()->InventoryManager->DataAssetToSprayEquipSlotMap)
        bElsewhere |= Pair.Value() && Old && Pair.Value()->EquippedSpray == Old;
    if (!bElsewhere)
        MarkEquipped(Old, false);
    MarkEquipped(Spray, true);
    Announce(&Slot->OnEquippedSprayChanged, 0);
}

static void PutCard(UPlayerCardInventoryModel* Card)
{
    UArsenalViewController* Arsenal = MenuClient()->GetArsenalViewController();
    if (!Card)
        return;
    for (auto& Pair : MenuClient()->InventoryManager->DataAssetToPlayerCardMap)
        MarkEquipped(Pair.Value(), Pair.Value() == Card);
    if (Arsenal && Arsenal->ViewModel)
    {
        Arsenal->ViewModel->EquippedPlayerCard = Card;
        Announce(&Arsenal->ViewModel->OnEquippedPlayerCardChanged, 0);
    }
}

static void PutTitle(UPlayerTitleInventoryModel* Title)
{
    UArsenalViewController* Arsenal = MenuClient()->GetArsenalViewController();
    if (!Title)
        return;
    for (auto& Pair : MenuClient()->InventoryManager->DataAssetToPlayerTitleMap)
        MarkEquipped(Pair.Value(), Pair.Value() == Title);
    if (Arsenal && Arsenal->ViewModel)
    {
        Arsenal->ViewModel->EquippedPlayerTitle = Title;
        Announce(&Arsenal->ViewModel->OnEquippedPlayerTitleChanged, 0);
    }
}

// Demandes des ecrans : ce sont les fonctions du jeu, dans l'ordre de leurs parametres.
static UObject* Asked[3] = {};

static void Remember(const char* Kind, UObject* Slot, UObject* Asset)
{
    const std::string Key = Slot ? AssetPath(Slot) : "-";
    if (Asset)
        MyChoices[{ Kind, Key }] = AssetPath(Asset);
    else
        MyChoices.erase({ Kind, Key });
    AresLog("[Menu] equipe: %s %s -> %s", Kind, Key.c_str(), NameOf(Asset).c_str());
}

static void FinishEquip()
{
    if (!WriteEquipment(MyChoices))
        AresLog("[Menu] ERREUR : %s non enregistre", kEquipmentFile);
    Announce(&MenuClient()->InventoryManager->OnContentEquippedChanged, 0);
}

static void AskSkinAndChroma()
{
    UInventoryManager* Items = MenuClient()->InventoryManager;
    PutSkin(Items->GetEquippableModel((UEquippableDataAsset*)Asked[0]), Items->GetEquippableSkinModel((UEquippableSkinDataAsset*)Asked[1]), Asked[2] ? Items->GetEquippableSkinChromaModel((UEquippableSkinChromaDataAsset*)Asked[2]) : nullptr);
    Remember("skin", Asked[0], Asked[1]);
    Remember("chroma", Asked[0], Asked[2]);
    FinishEquip();
}

static void AskSkin()
{
    UEquippableSkinInventoryModel* Skin = (UEquippableSkinInventoryModel*)Asked[0];
    if (!Skin || !Skin->ParentEquippable)
        return;
    PutSkin(Skin->ParentEquippable, Skin, Skin->EquippedChroma);
    Remember("skin", Skin->ParentEquippable->EquippableDataAsset, Skin->EquippableSkinDataAsset);
    Remember("chroma", Skin->ParentEquippable->EquippableDataAsset, Skin->EquippedChroma ? Skin->EquippedChroma->EquippableSkinChromaDataAsset : nullptr);
    FinishEquip();
}

static void AskCharm()
{
    UEquippableCharmInstanceInventoryModel* Charm = (UEquippableCharmInstanceInventoryModel*)Asked[1];
    PutCharm(MenuClient()->InventoryManager->GetEquippableModel((UEquippableDataAsset*)Asked[0]), Charm);
    Remember("charm", Asked[0], Charm ? Charm->EquippableCharmDataAsset : nullptr);
    FinishEquip();
}

static void AskSpray()
{
    UInventoryManager* Items = MenuClient()->InventoryManager;
    PutSpray(Items->GetSprayEquipSlotModel((USprayEquipSlotDataAsset*)Asked[0]), Asked[1] ? Items->GetSprayModel((USprayDataAsset*)Asked[1]) : nullptr);
    Remember("spray", Asked[0], Asked[1]);
    FinishEquip();
}

static void AskCard()
{
    Remember("card", nullptr, Asked[0]);
    FinishEquip();
    PutCard(MenuClient()->InventoryManager->GetPlayerCardModel((UPlayerCardDataAsset*)Asked[0]));
}

static void AskTitle()
{
    Remember("title", nullptr, Asked[0]);
    FinishEquip();
    PutTitle(MenuClient()->InventoryManager->GetPlayerTitleModel((UPlayerTitleDataAsset*)Asked[0]));
}

static bool ReadAsked(void* Stack, int Count)
{
    __try
    {
        for (int i = 0; i < Count; i++)
        {
            alignas(16) uint8 Value[0x10] = {};
            StepParam(Stack, Value);
            Asked[i] = *(UObject**)Value;
        }
        if (!CodeOf(Stack)) // appel venu de la DLL ou du jeu, pas d'un blueprint
            return true;
        if (*CodeOf(Stack) != 0x16) // fin des parametres
            return false;
        ++CodeOf(Stack);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

template <void (*Apply)(), int Count>
struct TEquipHook
{
    static inline UFunction::FNativeFuncPtr OG = nullptr;
    static void Fixed(void* Context, void* Stack, void* Result)
    {
        uint8* Start = CodeOf(Stack);
        Asked[0] = Asked[1] = Asked[2] = nullptr;
        if (MenuStage != 1 || !ReadAsked(Stack, Count))
        {
            CodeOf(Stack) = Start;
            OG(Context, Stack, Result);
            return;
        }
        if (!RunGuarded(Apply))
            AresLog("[Menu] ERREUR : equipement refuse");
    }
    static int Install(const char* Name) { return ReplaceNative(UArsenalViewController::StaticClass(), Name, Fixed, OG); }
};

static void FillItemsUnsafe()
{
    UInventoryManager* Items = MenuClient()->InventoryManager;
    if (!Items->DataAssetToSprayMap.Num())
        Items->BuildSprayCatalog();
    if (!Items->DataAssetToSprayEquipSlotMap.Num())
        Items->BuildSprayEquipSlotCatalog();
    if (!Items->DataAssetToEquippableCharmMap.Num())
        Items->BuildCharmCatalog();
    if (!Items->DataAssetToPlayerCardMap.Num())
        Items->BuildPlayerCardCatalog();
    if (!Items->DataAssetToPlayerTitleMap.Num())
        Items->BuildPlayerTitleCatalog();
    OwnEverythingUnsafe();

    for (auto& Pair : Items->DataAssetToSprayMap)
        if (USprayInventoryModel* Spray = Pair.Value(); Spray && !Spray->SprayLevel && Spray->PossibleLevels.Num())
            Spray->SprayLevel = Spray->PossibleLevels[Spray->PossibleLevels.Num() - 1];

    if (!Items->EquippableCharmInstanceMap.Num()) // un exemplaire de chaque porte-bonheur
    {
        std::vector<std::pair<FGuid, UEquippableCharmInstanceInventoryModel*>> Made;
        for (auto& Pair : Items->DataAssetToEquippableCharmMap)
        {
            UEquippableCharmInventoryModel* Charm = Pair.Value();
            if (!Charm || !Charm->EquippableCharmDataAsset || !Charm->LevelInventoryModels.Num() || !Charm->LevelInventoryModels[0])
                continue;
            if (UEquippableCharmInstanceInventoryModel* Item = MakeModel<UEquippableCharmInstanceInventoryModel>(Items))
            {
                Item->InstanceID = Charm->EquippableCharmDataAsset->Uuid;
                Item->EquippableCharmDataAsset = Charm->EquippableCharmDataAsset;
                Item->EquippableCharmLevelDataAsset = Charm->LevelInventoryModels[0]->EquippableCharmLevelDataAsset;
                Made.push_back({ Item->InstanceID, Item });
            }
        }
        BuildTable(&Items->EquippableCharmInstanceMap, Made);
    }

    MyChoices = ReadEquipment();
    int Restored = 0;
    auto Chosen = [&Restored](const char* Kind, UObject* Slot, UObject* Asset) {
        const auto Found = MyChoices.find({ Kind, Slot ? AssetPath(Slot) : "-" });
        const bool bSame = Asset && Found != MyChoices.end() && Found->second == AssetPath(Asset);
        Restored += bSame;
        return bSame;
    };
    for (UEquippableInventoryModel* Weapon : Items->EquippableModels)
    {
        if (!Weapon || !Weapon->EquippableDataAsset)
            continue;
        UEquippableSkinInventoryModel* Skin = Weapon->EquippedSkin;
        for (UEquippableSkinInventoryModel* Possible : Weapon->PossibleSkins)
            if (Possible && Chosen("skin", Weapon->EquippableDataAsset, Possible->EquippableSkinDataAsset))
                Skin = Possible;
        if (!Skin)
            continue;
        UEquippableSkinChromaInventoryModel* Chroma = Skin->EquippedChroma;
        for (UEquippableSkinChromaInventoryModel* Possible : Skin->PossibleChromas)
            if (Possible && Chosen("chroma", Weapon->EquippableDataAsset, Possible->EquippableSkinChromaDataAsset))
                Chroma = Possible;
        PutSkin(Weapon, Skin, Chroma);
    }
    for (auto& Pair : Items->EquippableCharmInstanceMap)
        for (UEquippableInventoryModel* Weapon : Items->EquippableModels)
            if (Weapon && Pair.Value() && Chosen("charm", Weapon->EquippableDataAsset, Pair.Value()->EquippableCharmDataAsset))
                PutCharm(Weapon, Pair.Value());
    for (auto& Slot : Items->DataAssetToSprayEquipSlotMap)
        for (auto& Pair : Items->DataAssetToSprayMap)
            if (Slot.Value() && Pair.Value() && Chosen("spray", Slot.Value()->SprayEquipSlotDataAsset, Pair.Value()->SprayDataAsset))
                PutSpray(Slot.Value(), Pair.Value());
    for (auto& Pair : Items->DataAssetToPlayerCardMap)
        if (Pair.Value() && Chosen("card", nullptr, Pair.Value()->PlayerCardDataAsset))
            PutCard(Pair.Value());
    for (auto& Pair : Items->DataAssetToPlayerTitleMap)
        if (Pair.Value() && Chosen("title", nullptr, Pair.Value()->PlayerTitleDataAsset))
            PutTitle(Pair.Value());

    int Locked = 0;
    for (auto& Pair : Items->DataAssetToEquippableSkinMap)
        Locked += Pair.Value() && !Pair.Value()->GetIsUnlocked();
    static int Hooks = -1;
    if (Hooks < 0)
        Hooks = TEquipHook<AskSkinAndChroma, 3>::Install("SetSkinAndChromaForGun") + TEquipHook<AskSkin, 1>::Install("EquipSkin") + TEquipHook<AskCharm, 2>::Install("EquipBuddy")
            + TEquipHook<AskCharm, 1>::Install("UnequipBuddy") + TEquipHook<AskSpray, 2>::Install("EquipSpray") + TEquipHook<AskSpray, 1>::Install("UnequipSpray")
            + TEquipHook<AskCard, 1>::Install("EquipPlayerCard") + TEquipHook<AskTitle, 1>::Install("EquipPlayerTitle");
    AresLog("[Menu] objets: skins=%d (encore verrouilles %d) tags=%d emplacements=%d porte-bonheur=%d/%d cartes=%d titres=%d; choix relus=%d, fonctions=%d/8", Items->DataAssetToEquippableSkinMap.Num(), Locked, Items->DataAssetToSprayMap.Num(),
        Items->DataAssetToSprayEquipSlotMap.Num(), Items->EquippableCharmInstanceMap.Num(), Items->DataAssetToEquippableCharmMap.Num(), Items->DataAssetToPlayerCardMap.Num(), Items->DataAssetToPlayerTitleMap.Num(), Restored, Hooks);
}

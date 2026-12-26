#include <pch.h>
#include <Headers/Modules/ShooterGame/AresInventory.h>
INIT_MODULE(AresInventory);

// UValueDisagreementTimer : "la valeur predite a change". Ce minuteur n'est cree
// que cote client, mais l'exe client appelle aussi cette fonction en mode serveur
// (zoom de la Vandal, munitions, etats de l'arme...) avec un pointeur nul.
static void (*OnPredictedValueChangedOG)(UValueDisagreementTimer* _this);
static void OnPredictedValueChanged(UValueDisagreementTimer* _this)
{
    if (_this)
        OnPredictedValueChangedOG(_this);
}

void AresLog(const char* Format, ...); // Launch.cpp

// ---------------------------------------------------------------------------
// Etats d'arme (preparation, repos, tir, coup de couteau...) et munitions.
//
// Le client predit son etat, puis revient a celui du serveur si les deux
// different trop longtemps. Un etat serveur absent ou en retard laisserait l'arme
// sans etat : animation coupee, ni coup ni tir. Tant que le serveur n'a envoye que
// l'etat initial, on garde donc la prediction du client ; ensuite, retour normal.
// ---------------------------------------------------------------------------
#include "Equipment.h"

static std::string NameOf(UObject* Object) { return Object ? Object->GetName() : "None"; }
static UObject* OwnerOf(void* Component) { return *(UObject**)(__int64(Component) + 0xF8); }
static int OwnerRole(void* Component) { return ((int (*)(void*))(ImageBase + 0x338C000))(Component); }
static UObject* PredictedState(void* Machine) { return *(UObject**)(__int64(Machine) + 0x1A8); }
static UObject* AuthState(void* Machine) { return *(UObject**)(__int64(Machine) + 0x1B0); }

static void LogState(const char*, UObject*, UObject*) {}

void OnSpikeState(UObject* Machine, UObject* State); // MatchFlow.cpp
void OnFiringState(UObject* Weapon, bool bFiring);   // Bots.inl
void OnOmenReturn(UObject* Ability);                 // Omen.inl
void OnSovaState(UObject* Ability, UObject* State);  // Sova.inl
void OnThrowState(UObject* Weapon, bool bBurst);     // Bots.inl
void OnSwingState(UObject* Weapon, bool bHeavy);     // Bots.inl

static void (*SetCurrentStateOG)(UObject* Machine, UObject* State);
static void SetCurrentState(UObject* Machine, UObject* State)
{
    if (OwnerRole(Machine) == 3)
    {
        OnSpikeState(Machine, State);
        const std::string Name = State ? State->GetName() : "";
        if (Name == "TeleportState_Return")
            OnOmenReturn(OwnerOf(Machine));
        OnSovaState(OwnerOf(Machine), State);
        if (Name.find("ZoomState") != 0) // le zoom a sa propre machine
            OnFiringState(*(UObject**)(__int64(Machine) + 0xF8), Name.find("Firing") != std::string::npos);
        if (Name.find("ProjectileFireState") != std::string::npos && PredictedState(Machine) != State) // kunais : pas de munitions
            OnThrowState(OwnerOf(Machine), Name.find("Burst") == 0);
        if (Name.find("MeleeAttackState") == 0 && AuthState(Machine) != State) // coup de couteau
            OnSwingState(OwnerOf(Machine), Name.find("Alt") != std::string::npos);
    }
    LogState("change", Machine, State);
    SetCurrentStateOG(Machine, State);
}

static std::unordered_map<UObject*, int> StateUpdates; // client : etats recus par machine
static void (*OnRepAuthStateOG)(UObject* Machine);
static void OnRepAuthState(UObject* Machine)
{
    ++StateUpdates[Machine];
    LogState("recu du serveur", Machine, AuthState(Machine));
    OnRepAuthStateOG(Machine);
}

static void (*RevertToAuthStateOG)(UObject* Machine);
static void RevertToAuthState(UObject* Machine)
{
    const bool bLive = (StateUpdates[Machine] >= 2 || OwnerRole(Machine) == 1) && AuthState(Machine); // role 1 : arme d'un bot
    if (PredictedState(Machine) != AuthState(Machine))
        LogState(bLive ? "retour au serveur" : "retour evite", Machine, AuthState(Machine));
    if (bLive)
        RevertToAuthStateOG(Machine);
}

static void (*RevertToAuthAmountOG)(UResourceComponent* Resource);
static void RevertToAuthAmount(UResourceComponent* Resource)
{
    if (Resource->AuthResourceAmount <= 0 && Resource->PredictedResourceAmount > 0)
        return;
    RevertToAuthAmountOG(Resource);
}

// La valeur envoyee au client (AuthResourceAmount) n'est jamais ecrite dans ce
// build : on la recopie depuis celle que le serveur vient de calculer.
void OnAmmoChanged(UObject* Weapon, int32 Before, int32 After); // Bots.inl
static void (*SetResourceAmountOG)(UResourceComponent* Resource, int32 Amount);
static void SetResourceAmount(UResourceComponent* Resource, int32 Amount)
{
    const int32 Before = Resource->PredictedResourceAmount;
    SetResourceAmountOG(Resource, Amount);
    if (OwnerRole(Resource) != 3)
        return;
    Resource->AuthResourceAmount = Resource->PredictedResourceAmount;
    if (Resource->IsA(UAmmoComponent::StaticClass()))
        OnAmmoChanged(Resource->Outer, Before, Resource->PredictedResourceAmount);
}

// ---------------------------------------------------------------------------
// Zoom (Vandal). AuthZoomTransition n'est ecrite nulle part dans ce build : elle
// reste a zero, donc avec un champ de vision nul, et le client qui s'aligne dessus
// affiche un ecran uni. Le serveur l'initialise et la tient a jour ici.
// ---------------------------------------------------------------------------
static void SetUnzoomed(UZoomComponent* Zoom, FZoomTransition& Out)
{
    auto GetDefaultFov = (float (*)(UZoomComponent*, bool))((*(void***)Zoom)[0x410 / 8]);
    FZoomTransitionDescription& Desc = Out.TransitionDescription;
    Desc.SourceFov = Desc.TargetFov = GetDefaultFov(Zoom, false);
    Desc.SourceFov1P = Desc.TargetFov1P = GetDefaultFov(Zoom, true);
    Desc.SourceZoomLevel = Desc.TargetZoomLevel = -1;
    Desc.TotalTransitionTimeDuration = 0.f;
    Desc.CooldownOption = EZoomCooldownOption::NoCooldown;
    Out.TransitionState = EZoomTransitionState::Completed;
}

static void PublishZoom(UZoomComponent* Zoom)
{
    if (OwnerRole(Zoom) == 3 && Zoom->ClientPredictedZoomTransition.TransitionDescription.TargetFov > 0.f)
        Zoom->AuthZoomTransition = Zoom->ClientPredictedZoomTransition;
}

static void (*ZoomBeginPlayOG)(UZoomComponent* Zoom);
static void ZoomBeginPlay(UZoomComponent* Zoom)
{
    ZoomBeginPlayOG(Zoom);
    if (OwnerRole(Zoom) != 3)
        return;
    SetUnzoomed(Zoom, Zoom->ClientPredictedZoomTransition);
    PublishZoom(Zoom);
}

static void (*StartZoomTransitionOG)(UZoomComponent* Zoom, const FZoomTransitionDescription* Desc);
static void StartZoomTransition(UZoomComponent* Zoom, const FZoomTransitionDescription* Desc)
{
    StartZoomTransitionOG(Zoom, Desc);
    PublishZoom(Zoom);
}

static void (*ZoomTransitionDoneOG)(UZoomComponent* Zoom);
static void ZoomTransitionDone(UZoomComponent* Zoom)
{
    ZoomTransitionDoneOG(Zoom);
    PublishZoom(Zoom);
}

static void (*ZoomCooldownDoneOG)(UZoomComponent* Zoom);
static void ZoomCooldownDone(UZoomComponent* Zoom)
{
    ZoomCooldownDoneOG(Zoom);
    PublishZoom(Zoom);
}

// Client : ne jamais s'aligner sur un champ de vision nul.
static void (*RevertToAuthZoomOG)(UZoomComponent* Zoom);
static void RevertToAuthZoom(UZoomComponent* Zoom)
{
    const FZoomTransitionDescription& Auth = Zoom->AuthZoomTransition.TransitionDescription;
    const bool bValid = Auth.TargetFov > 0.f;
    if (bValid)
        RevertToAuthZoomOG(Zoom);
    else if (Zoom->ClientPredictedZoomTransition.TransitionDescription.TargetFov <= 0.f)
        SetUnzoomed(Zoom, Zoom->ClientPredictedZoomTransition);
}

// ---------------------------------------------------------------------------
// Skin par defaut. Au demarrage, l'arme monte son skin, son viseur et ses
// accessoires d'apres des champs que le serveur doit remplir (0x195E180). Restes
// vides, la Vandal n'avait ni viseur, ni alignement de visee, ni nom. On les
// remplit juste avant, des deux cotes, a partir de la fiche de l'arme.
// ---------------------------------------------------------------------------
template <typename T>
static T* LoadAsset(const TSoftClassPtr<UClass>& Ref)
{
    UClass* Class = UKismetSystemLibrary::LoadClassAsset_Blocking(Ref);
    return Class && Class->DefaultObject ? Class->DefaultObject->Cast<T>() : nullptr;
}

// Index des fiches du jeu (agents, armes, sorts, icones). Il est normalement rempli
// apres la connexion en ligne, qui n'a pas lieu ici : on appelle son chargement
// (0x1A17EB0), qui lit seulement les fichiers du jeu. Fil du jeu uniquement.
void LoadContentIndex()
{
    static bool bDone = false;
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World && World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    if (bDone || !Game || !Game->ContentIndexInstance)
        return;
    bDone = true;

    UContentIndex* Index = Game->ContentIndexInstance;
    const uint64 Start = GetTickCount64();
    const bool bAlready = Index->bContentInitialized;
    if (!bAlready)
        ((void (*)(UContentIndex*))(ImageBase + 0x1A17EB0))(Index);
    AresLog("[Nihon][Content] Index %s in %llu ms (equippables=%d, characters=%d)", bAlready ? "ready" : "loaded", GetTickCount64() - Start, Index->Equippables.Num(), Index->ServiceIdToCharacter.Num());
}

static UEquippableDataAsset* FindWeaponAsset(UClass* WeaponClass)
{
    if (!WeaponClass)
        return nullptr;
    static std::unordered_map<UClass*, UEquippableDataAsset*> Cache;
    auto It = Cache.find(WeaponClass);
    if (It != Cache.end())
        return It->second;

    const std::string Path = UKismetSystemLibrary::GetPathName(WeaponClass).ToString();
    auto Matches = [&Path](UEquippableDataAsset* Asset) { return Asset && Asset->Equippable.ObjectID.AssetPathName.GetRawString() == Path; };

    for (UEquippableDataAsset* Asset : GetObjectsOfClass<UEquippableDataAsset>())
        if (Matches(Asset))
            return Cache[WeaponClass] = Asset;

    const size_t Slash = Path.rfind('/');
    const size_t Parent = Slash == std::string::npos || Slash == 0 ? std::string::npos : Path.rfind('/', Slash - 1);
    if (Parent == std::string::npos || Path.compare(0, 18, "/Game/Equippables/") != 0)
        return nullptr;
    const std::string Name = Path.substr(Parent + 1, Slash - Parent - 1) + "PrimaryAsset";
    UClass* AssetClass = FindObject<UClass>(Path.substr(0, Slash + 1) + Name + "." + Name + "_C");
    UEquippableDataAsset* Asset = AssetClass && AssetClass->DefaultObject ? AssetClass->DefaultObject->Cast<UEquippableDataAsset>() : nullptr;
    if (Matches(Asset))
        return Cache[WeaponClass] = Asset;
    return nullptr;
}

bool bArmingBot = false;
AAresEquippable* CopySkinFrom = nullptr;

// Reads the player's equipped skin, level, chroma, and buddy directly from Valorant 1.08's
// UPersonalizationManagerV2::PlayerMapping (populated by the backend loadout).
static bool ApplyPersonalizationSkin(AAresEquippable* Weapon, UEquippableDataAsset* Asset)
{
    UWorld* World = UWorld::GetWorld();
    if (!World || !Asset)
        return false;

    UPersonalizationManagerV2* PM = UPersonalizationManagerV2::GetPersonalizationManagerV2(World);
    if (!PM)
        return false;

    const TArray<FEquippableMapping>& Mappings = PM->PlayerMapping.EquippableMappings;
    for (int32 i = 0; i < Mappings.Num(); ++i)
    {
        const FEquippableMapping& M = Mappings[i];
        if (!M.EquippableDataAsset)
            continue;
        const bool bMatch = (M.EquippableDataAsset == Asset) ||
                            (M.EquippableDataAsset->Uuid.A == Asset->Uuid.A &&
                             M.EquippableDataAsset->Uuid.B == Asset->Uuid.B &&
                             M.EquippableDataAsset->Uuid.C == Asset->Uuid.C &&
                             M.EquippableDataAsset->Uuid.D == Asset->Uuid.D);
        if (!bMatch)
            continue;

        if (M.EquippableSkinDataAsset)
        {
            Weapon->SkinDataAsset = M.EquippableSkinDataAsset;
            Weapon->SkinDataAssetId = M.EquippableSkinDataAsset->Uuid;

            UEquippableSkinLevelDataAsset* Level = M.EquippableSkinLevelDataAsset;
            if (!Level && M.EquippableSkinDataAsset->Levels.Num() > 0)
                Level = LoadAsset<UEquippableSkinLevelDataAsset>(M.EquippableSkinDataAsset->Levels[0]);
            if (Level)
            {
                Weapon->SkinLevelDataAsset = Level;
                Weapon->SkinLevelDataAssetId = Level->Uuid;
            }

            UEquippableSkinChromaDataAsset* Chroma = M.EquippableSkinChromaDataAsset;
            if (!Chroma)
                Chroma = LoadAsset<UEquippableSkinChromaDataAsset>(M.EquippableSkinDataAsset->DefaultChroma);
            if (Chroma)
            {
                Weapon->ChromaDataAsset = Chroma;
                Weapon->ChromaDataAssetId = Chroma->Uuid;
            }
        }

        if (M.EquippableCharmDataAsset)
        {
            Weapon->CharmDataAsset = M.EquippableCharmDataAsset;
            Weapon->CharmDataAssetId = M.EquippableCharmDataAsset->Uuid;
            UEquippableCharmLevelDataAsset* CharmLvl = M.EquippableCharmLevelDataAsset;
            if (!CharmLvl && M.EquippableCharmDataAsset->Levels.Num() > 0)
                CharmLvl = LoadAsset<UEquippableCharmLevelDataAsset>(M.EquippableCharmDataAsset->Levels[0]);
            if (CharmLvl)
            {
                Weapon->CharmLevelDataAsset = CharmLvl;
                Weapon->CharmLevelDataAssetId = CharmLvl->Uuid;
            }
        }
        return Weapon->SkinDataAsset != nullptr;
    }
    return false;
}

static bool IsLocalPlayerWeapon(AAresEquippable* Weapon)
{
    if (!Weapon)
        return false;
    if (Weapon->Role == ENetRole::ROLE_AutonomousProxy)
        return true;
    UWorld* World = UWorld::GetWorld();
    if (!World)
        return false;
    APlayerController* LocalPC = UGameplayStatics::GetPlayerController(World, 0);
    if (!LocalPC || !LocalPC->Pawn)
        return false;
    return Weapon->MyPawn == LocalPC->Pawn || Weapon->Owner == LocalPC->Pawn || Weapon->Owner == LocalPC;
}

static UEquippableSkinDataAsset* FindRandomSkin(AAresEquippable* Weapon)
{
    static std::unordered_map<UClass*, std::vector<UEquippableSkinDataAsset*>> SkinCache;
    static std::unordered_map<UClass*, std::vector<size_t>> Bags;
    static bool bSeeded = false;
    if (!bSeeded)
    {
        bSeeded = true;
        srand((unsigned)GetTickCount64());
    }
    auto& List = SkinCache[Weapon->Class];
    if (List.empty())
    {
        const std::string Path = UKismetSystemLibrary::GetPathName(Weapon->Class).ToString();
        const std::string Folder = Path.substr(0, Path.rfind('/') + 1);
        for (UEquippableSkinDataAsset* Known : GetObjectsOfClass<UEquippableSkinDataAsset>())
        {
            const std::string Name = UKismetSystemLibrary::GetPathName(Known->Class).ToString();
            if (Name.find(Folder) == 0 && Name.find("/Standard/") == std::string::npos)
                List.push_back(Known);
        }
    }
    if (List.empty())
        return nullptr;
    auto& Bag = Bags[Weapon->Class];
    if (Bag.empty())
    {
        for (size_t i = 0; i < List.size(); ++i)
            Bag.push_back(i);
    }
    const size_t Pick = rand() % Bag.size();
    const size_t Idx = Bag[Pick];
    Bag.erase(Bag.begin() + Pick);
    return List[Idx];
}

static void SetDefaultSkin(AAresEquippable* Weapon)
{
    UEquippableDataAsset* Asset = FindWeaponAsset(Weapon->Class);
    if (!Asset)
        return;

    const bool bCopy = CopySkinFrom && CopySkinFrom->Class == Weapon->Class && CopySkinFrom->SkinDataAsset;
    if (bCopy)
    {
        Weapon->SkinDataAsset = CopySkinFrom->SkinDataAsset;
        Weapon->SkinDataAssetId = CopySkinFrom->SkinDataAssetId;
        Weapon->SkinLevelDataAsset = CopySkinFrom->SkinLevelDataAsset;
        Weapon->SkinLevelDataAssetId = CopySkinFrom->SkinLevelDataAssetId;
        Weapon->ChromaDataAsset = CopySkinFrom->ChromaDataAsset;
        Weapon->ChromaDataAssetId = CopySkinFrom->ChromaDataAssetId;
        Weapon->CharmDataAsset = CopySkinFrom->CharmDataAsset;
        Weapon->CharmDataAssetId = CopySkinFrom->CharmDataAssetId;
        Weapon->CharmLevelDataAsset = CopySkinFrom->CharmLevelDataAsset;
        Weapon->CharmLevelDataAssetId = CopySkinFrom->CharmLevelDataAssetId;
    }
    else if (!bArmingBot && Weapon->Role != ENetRole::ROLE_Authority &&
             (IsLocalPlayerWeapon(Weapon) || (!Weapon->Owner && !Weapon->MyPawn)))
    {
        // Apply local lobby skin to our own weapons AND our dropped ground weapons
        // (bot weapons already carry a non-default replicated SkinDataAsset, so they are preserved).
        UEquippableSkinDataAsset* DefSkin = LoadAsset<UEquippableSkinDataAsset>(Asset->DefaultSkin);
        if (!Weapon->SkinDataAsset || Weapon->SkinDataAsset == DefSkin)
            ApplyPersonalizationSkin(Weapon, Asset);
    }

    if (!Weapon->SkinDataAsset)
    {
        UEquippableSkinDataAsset* Skin = nullptr;
        if (bArmingBot && Weapon->Role == ENetRole::ROLE_Authority)
            Skin = FindRandomSkin(Weapon);
        if (!Skin)
            Skin = LoadAsset<UEquippableSkinDataAsset>(Asset->DefaultSkin);

        if (Skin)
        {
            Weapon->SkinDataAsset = Skin;
            Weapon->SkinDataAssetId = Skin->Uuid;
            if (Skin->Levels.Num() > 0)
            {
                if (auto* Level = LoadAsset<UEquippableSkinLevelDataAsset>(Skin->Levels[0]))
                {
                    Weapon->SkinLevelDataAsset = Level;
                    Weapon->SkinLevelDataAssetId = Level->Uuid;
                }
            }
            if (auto* Chroma = LoadAsset<UEquippableSkinChromaDataAsset>(Skin->DefaultChroma))
            {
                Weapon->ChromaDataAsset = Chroma;
                Weapon->ChromaDataAssetId = Chroma->Uuid;
            }
        }
    }

    if (Weapon->AttachmentDataAssets.Num() == 0 && Weapon->AttachmentDataAssetIds.Num() == 0)
    {
        for (auto& Ref : Asset->ForcedAttachments)
        {
            if (auto* Attachment = LoadAsset<UEquippableAttachmentDataAsset>(Ref))
            {
                Weapon->AttachmentDataAssets.Add(Attachment);
                Weapon->AttachmentDataAssetIds.Add(Attachment->Uuid);
            }
        }
    }
}

static void (*EquippableBeginPlayOG)(AAresEquippable* Weapon);
static void EquippableBeginPlay(AAresEquippable* Weapon)
{
    LoadContentIndex();
    SetDefaultSkin(Weapon);
    EquippableBeginPlayOG(Weapon);
}

void InstallWeaponHooks(bool bClient)
{
    Hooking::Hook(ImageBase + 0x18D98F0, SetCurrentState, SetCurrentStateOG);
    Hooking::Hook(ImageBase + 0x195F110, EquippableBeginPlay, EquippableBeginPlayOG);
    if (bClient)
    {
        Hooking::Hook(ImageBase + 0x18D8B00, OnRepAuthState, OnRepAuthStateOG);
        Hooking::Hook(ImageBase + 0x19B4E20, RevertToAuthState, RevertToAuthStateOG);
        Hooking::Hook(ImageBase + 0x18CA6E0, RevertToAuthAmount, RevertToAuthAmountOG);
        Hooking::Hook(ImageBase + 0x1875660, RevertToAuthZoom, RevertToAuthZoomOG);
    }
    else
    {
        Hooking::Hook(ImageBase + 0x18CDC90, SetResourceAmount, SetResourceAmountOG);
        Hooking::Hook(ImageBase + 0x1858070, ZoomBeginPlay, ZoomBeginPlayOG);
        Hooking::Hook(ImageBase + 0x185B4A0, StartZoomTransition, StartZoomTransitionOG);
        Hooking::Hook(ImageBase + 0x186AF20, ZoomTransitionDone, ZoomTransitionDoneOG);
        Hooking::Hook(ImageBase + 0x186AEB0, ZoomCooldownDone, ZoomCooldownDoneOG);
    }

    // Une fonction non detournee laisse son pointeur d'origine a zero.
    const bool bOk = SetCurrentStateOG && EquippableBeginPlayOG && (bClient
        ? OnRepAuthStateOG && RevertToAuthStateOG && RevertToAuthAmountOG && RevertToAuthZoomOG
        : SetResourceAmountOG && ZoomBeginPlayOG && StartZoomTransitionOG && ZoomTransitionDoneOG && ZoomCooldownDoneOG);
    AresLog("[Nihon][Weapon] Hooks (%s): %s", bClient ? "client" : "server", bOk ? "OK" : "FAILED");
}

void AresInventory::Init()
{
    InstallWeaponHooks(false);
    Hooking::Hook(ImageBase + 0x1E0F5F0, OnPredictedValueChanged, OnPredictedValueChangedOG);
    Hooking::Rel32Hook(ImageBase + 0x1E8269C, AuthCreateAndAddItem); // operande du call situe en 0x1E8269B
    Hooking::Hook(ImageBase + 0x1999C60, AuthCreateAndAddEquippable);
}

AAresEquippable* AresInventory::AuthCreateAndAddEquippable(UAresInventory* _this, TSubclassOf<class AAresEquippable> EquippableClass)
{
    AAresEquippable* ClassDefaultObject = EquippableClass->DefaultObject->Cast<AAresEquippable>();
    if (!ClassDefaultObject)
        return nullptr;

    AAresItem* Item = AuthCreateAndAddItem(_this, EquippableClass, EInventoryTransaction::Other, ClassDefaultObject->EquippableSlot);
    if (!Item)
        return nullptr;

    return Item->Cast<AAresEquippable>();
}

AAresItem* AresInventory::AuthCreateAndAddItem(UAresInventory* _this, TSubclassOf<class AAresItem> ItemClass, EInventoryTransaction Transaction, EAresItemSlot TargetSlot)
{
    if (!ItemClass || !((UObject*)(UClass*)ItemClass)->IsA(UClass::StaticClass()))
        return nullptr;
    AAresItem* Item = SpawnActor(ItemClass, _this->ShooterCharacterOwner->GetTransform(), _this->ShooterCharacterOwner, 
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn)->Cast<AAresItem>();
    if (!Item)
        return nullptr;

    // Par defaut le client du proprietaire recoit l'objet en SimulatedProxy, comme
    // l'arme d'un autre joueur : ni animation, ni tir, munitions ignorees. Le moteur
    // retablit lui-meme SimulatedProxy pour les autres clients.
    Item->RemoteRole = ENetRole::ROLE_AutonomousProxy;

    uint8 SlotIndex = (uint8)TargetSlot;

    _this->ItemSlots[SlotIndex]->Contents = Item;
    _this->ItemSlots[SlotIndex]->SlotType = TargetSlot;
    _this->ItemSlots[SlotIndex]->OnRep_Contents();

    _this->OnRep_ItemSlots();
    _this->ShooterCharacterOwner->OnInventoryItemsChanged();

    return Item;
}
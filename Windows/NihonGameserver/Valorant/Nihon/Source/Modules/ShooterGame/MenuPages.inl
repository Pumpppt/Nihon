// Inclus par MainMenu.inl : contenu local des pages Collection, Carriere et Boutique.
//
// Ces pages attendent des reponses de services en ligne absents ici. On remplit donc leurs
// modeles de donnees avec les fichiers du jeu, le rang local (Ares_Rang.txt) et l'historique
// local (Ares_Parties.txt). La boutique est une vitrine : on ouvre les fiches, rien ne s'achete.
#include <random>
#include <sstream>
#include <unordered_set>

static const char* kMatchesFile = "Ares_Parties.txt";
static const uint64 kTicksPerDay = 864000000000ull;

static uint64 NowTicks() // heure UTC au format du jeu : dixiemes de microseconde depuis l'an 1
{
    FILETIME Time{};
    GetSystemTimeAsFileTime(&Time);
    return (((uint64)Time.dwHighDateTime << 32) | Time.dwLowDateTime) + 504911232000000000ull;
}

static FDateTime MakeDate(uint64 Ticks)
{
    FDateTime Date{};
    memcpy(&Date, &Ticks, sizeof(Ticks));
    return Date;
}

static UAresClientGameInstance* MenuClient()
{
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World && World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    return Game ? Game->ClientGameInstance : nullptr;
}

static std::string RefPath(const TSoftClassPtr<UClass>& Ref) { return Ref.ObjectID.AssetPathName.GetRawString(); }
static std::string AssetPath(UObject* Asset) { return Asset ? UKismetSystemLibrary::GetPathName(Asset->Class).ToString() : ""; }

template <typename T>
static T* MakeModel(UObject* Outer)
{
    UObject* Made = UGameplayStatics::SpawnObject(T::StaticClass(), Outer);
    return Made ? Made->Cast<T>() : nullptr;
}

// Exemplaires d'un ecran, y compris les modeles vides (leurs elements sont nuls).
static std::vector<UObject*> FindScreens(const char* ClassName)
{
    std::vector<UObject*> Found;
    std::unordered_map<UClass*, bool> Known;
    for (int i = 0; i < UObject::GObjects->Num(); i++)
    {
        UObject* Object = (UObject*)BasicFilesImpleUtils::GetObjectByIndex(i);
        if (!Object || !Object->Class)
            continue;
        auto Class = Known.find(Object->Class);
        if (Class == Known.end())
            Class = Known.emplace(Object->Class, Object->Class->GetName() == ClassName).first;
        if (Class->second && Object->GetName().find("Default__") != 0)
            Found.push_back(Object);
    }
    return Found;
}

static UObject* PartOf(UObject* Screen, const char* Name)
{
    UObject** Part = ValueOf<UObject*>(Screen, Name);
    return Part ? *Part : nullptr;
}

static void ShowOnly(UObject* Widget) // visible, mais ne recoit plus les clics
{
    uint8 HitTestInvisible = 3;
    if (Widget)
        CallUi(Widget, "SetVisibility", &HitTestInvisible);
}

static void WriteText(UObject* Widget, const std::wstring& Text)
{
    if (!Widget)
        return;
    struct { FText Text; } Parms{ UKismetTextLibrary::Conv_StringToText(FString(Text.c_str())) };
    CallUi(Widget, "SetText", &Parms);
}

// ---------------------------------------------------------------------------
// Collection : l'image d'une case est celle de la variante de couleur equipee.
// ---------------------------------------------------------------------------
static void FillChromasUnsafe()
{
    UAresClientGameInstance* Client = MenuClient();
    int Skins = 0, Set = 0;
    for (UEquippableInventoryModel* Weapon : Client->InventoryManager->EquippableModels)
        for (int i = 0; Weapon && i < Weapon->PossibleSkins.Num(); i++)
        {
            UEquippableSkinInventoryModel* Skin = Weapon->PossibleSkins[i];
            if (!Skin || !Skin->EquippableSkinDataAsset)
                continue;
            ++Skins;
            const std::string Default = RefPath(Skin->EquippableSkinDataAsset->DefaultChroma);
            for (UEquippableSkinChromaInventoryModel* Chroma : Skin->PossibleChromas)
                if (!Skin->EquippedChroma && Chroma && AssetPath(Chroma->EquippableSkinChromaDataAsset) == Default)
                    Skin->EquippedChroma = Chroma;
            if (!Skin->EquippedChroma && Skin->PossibleChromas.Num())
                Skin->EquippedChroma = Skin->PossibleChromas[0];
            Set += Skin->EquippedChroma != nullptr;
        }
    AresLog("[Menu] images des armes: couleur posee sur %d skins sur %d", Set, Skins);
}

#include "MenuItems.inl"

// ---------------------------------------------------------------------------
// Carriere
// ---------------------------------------------------------------------------
struct FPlayedMatch
{
    uint64 Date = 0;
    int Ours = 0, Theirs = 0, Kills = 0, Deaths = 0, Score = 0, Before = 0, After = 0, Move = 0;
    std::string Agent, Map;
};

static void RecordMatch(int Ours, int Theirs, int Kills, int Deaths, int Score, int Before, int After, int Move, const std::string& Map) // Ranked.inl
{
    std::ofstream File(kMatchesFile, std::ios::app);
    File << NowTicks() << ' ' << Ours << ' ' << Theirs << ' ' << Kills << ' ' << Deaths << ' ' << Score << ' ' << Before << ' ' << After << ' ' << Move << ' ' << (PickedCode.empty() ? "?" : PickedCode) << ' ' << Map << std::endl;
    if (!File.good())
        AresLog("[Classe] ERREUR : partie non ajoutee a l'historique");
}

static std::vector<FPlayedMatch> ReadMatches() // les 20 dernieres, la plus recente d'abord
{
    std::vector<FPlayedMatch> Matches;
    std::ifstream File(kMatchesFile);
    std::string Line;
    while (std::getline(File, Line))
    {
        FPlayedMatch Match;
        std::istringstream Text(Line);
        if (Text >> Match.Date >> Match.Ours >> Match.Theirs >> Match.Kills >> Match.Deaths >> Match.Score >> Match.Before >> Match.After >> Match.Move >> Match.Agent >> Match.Map)
            if (Match.Before >= 0 && Match.Before <= kLastTier && Match.After >= 0 && Match.After <= kLastTier && Match.Move >= 0 && Match.Move <= 9)
                Matches.push_back(Match);
    }
    std::reverse(Matches.begin(), Matches.end());
    if (Matches.size() > 20)
        Matches.resize(20);
    return Matches;
}

static uint8 CareerState[8] = {}; // ce que doivent valoir les indicateurs du modele
static bool bCareerReady = false;
static std::vector<FPlayedMatch> PlayedMatches; // lues a l'ouverture du menu

// Les indicateurs "charge / en cours / erreur" n'ont pas de nom connu : on les reconnait en
// demandant au modele ce qu'il en pense, un octet a la fois.
static bool FindCareerState(UMatchHistoryViewModel* Model)
{
    uint8 Before[8];
    memcpy(Before, Model->Pad_E0, sizeof(Before));
    for (int i = 0; i < 8; i++)
    {
        memset(Model->Pad_E0, 0, sizeof(Before));
        Model->Pad_E0[i] = 1;
        if (Model->GetHasLoadedMMRData() && !Model->GetIsLoadingData() && !Model->IsErrorState() && !Model->IsMMRErrorState())
        {
            memcpy(CareerState, Model->Pad_E0, sizeof(CareerState));
            AresLog("[Menu] Carriere: indicateur du rang en %d", i);
            return true;
        }
    }
    memcpy(Model->Pad_E0, Before, sizeof(Before));
    AresLog("[Menu] ERREUR : Carriere, indicateurs non reconnus");
    return false;
}

// Remplit un modele. L'ecran cree le sien : ce n'est pas celui de l'instance de jeu.
static void FillCareer(UMatchHistoryViewModel* Model)
{
    UAresClientGameInstance* Client = MenuClient();
    Model->CompetitiveTier = MyRank().Tier;
    Model->TotalGamesNeededForRating = Model->RecentGamesNeededForRating = Model->CurrentSeasonGamesNeededForRating = 0;
    Model->LoadedMatches.NumElements = 0;
    UContentIndex* Index = Client->InventoryManager->ContentIndex;
    UGameModeDataAsset* Mode = nullptr;
    for (auto& Pair : Index->ServiceIdToGameMode)
        if (Pair.Value().DataAsset && Pair.Value().DataAsset->GetName().find("Bomb") != std::string::npos)
            if (!Mode || Pair.Value().DataAsset->GetName().size() < Mode->GetName().size())
                Mode = Pair.Value().DataAsset;
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    for (const FPlayedMatch& From : PlayedMatches)
    {
        UMapDataAsset* Map = nullptr;
        for (auto& Pair : Index->ServiceIdToMap)
            if (Pair.Value().DataAsset && (Pair.Value().DataAsset->GetName().find(From.Map) != std::string::npos || (!Map && Pair.Value().DataAsset->GetName().find("Ascent") != std::string::npos)))
                Map = Pair.Value().DataAsset;
        UMatchViewModel* Match = MakeModel<UMatchViewModel>(Model);
        if (!Match || !Mode || !Map) // la ligne lit ces fiches sans verifier
            continue;
        Match->Kills = From.Kills;
        Match->Deaths = From.Deaths;
        Match->RoundsWon = Match->Points = From.Ours;
        Match->RoundsLost = Match->HighestEnemyPoints = From.Theirs;
        Match->DidPlayerWinMatch = From.Ours > From.Theirs;
        Match->PlayerMatchOutcome = From.Ours > From.Theirs ? EMatchOutcome::Win : EMatchOutcome::Loss;
        Match->PlayerPointsScoredInMatch = From.Score;
        Match->IsRanked = true;
        Match->QueueID = FString(L"competitive");
        const std::wstring Name = L"local-" + std::to_wstring(From.Date);
        Match->MatchID = FString(Name.c_str());
        Match->GameStartTime = MakeDate(From.Date);
        Match->MapData = Map;
        Match->GameModeData = Mode;
        Match->MMRMatchInfo.MatchID = FString(Name.c_str());
        Match->MMRMatchInfo.TierBeforeUpdate = From.Before;
        Match->MMRMatchInfo.TierAfterUpdate = From.After;
        Match->MMRMatchInfo.CompetitiveMovement = (ECompetitiveMovement)From.Move;
        for (UCharacterDataAsset* Agent : Agents)
            if (Agent->DeveloperName.ToString() == From.Agent)
            {
                Match->CharacterId = Agent->Uuid;
                UClass* Data = UKismetSystemLibrary::LoadClassAsset_Blocking(Agent->UIData);
                Match->CharacterData = Data && Data->DefaultObject ? Data->DefaultObject->Cast<UCharacterUIData>() : nullptr;
            }
        Match->HasData = true;
        Model->LoadedMatches.Add(Match);
    }
    AresLog("[Menu] Carriere: niveau=%d RR=%d, parties=%d sur %d lues", MyRank().Tier, MyRank().RR, Model->LoadedMatches.Num(), (int)PlayedMatches.size());
}

// Sur la page : la demande en ligne echoue et remet "erreur", on retablit l'etat local.
static void TickCareerUnsafe()
{
    static uint64 Next = 0;
    static std::unordered_map<UObject*, int> Passes; // passages deja faits sur cet ecran
    if (GetTickCount64() < Next)
        return;
    if (GetTickCount64() > Next + 1000) // la page vient d'etre rouverte
        Passes.clear();
    Next = GetTickCount64() + 300;

    for (UObject* Screen : FindScreens("MatchHistoryWidgetV2_C"))
    {
        if (!PartOf(Screen, "PageLoadingSwitcher")) // simple modele d'ecran
            continue;
        const int Pass = Passes[Screen]++;
        UMatchHistoryViewModel* Model = (UMatchHistoryViewModel*)PartOf(Screen, "MatchHistoryViewModel");
        if (!Model) // jamais relie : on lui donne le controleur de l'instance de jeu
        {
            UMatchHistoryViewController* Controller = MenuClient()->MatchHistoryViewController;
            if (Pass < 3)
                AresLog("[Menu] Carriere: ecran sans modele, controleur=%s modele=%s", NameOf(Controller).c_str(), NameOf(Controller ? Controller->MatchHistoryViewModel : nullptr).c_str());
            if (Pass && Controller && Controller->MatchHistoryViewModel)
                CallUi(Screen, "Init", &Controller);
            Model = (UMatchHistoryViewModel*)PartOf(Screen, "MatchHistoryViewModel");
        }
        if (!Model || (!bCareerReady && !(bCareerReady = FindCareerState(Model))))
            continue;

        const bool bState = memcmp(Model->Pad_E0, CareerState, sizeof(CareerState)) != 0;
        memcpy(Model->Pad_E0, CareerState, sizeof(CareerState));
        const bool bFill = !Pass || Model->LoadedMatches.Num() < (int)PlayedMatches.size();
        if (bFill && Pass < 20)
        {
            FillCareer(Model);
            struct { UMatchViewModel** Data; int32 Num, Max; } Added{ Model->LoadedMatches.Data, Model->LoadedMatches.NumElements, Model->LoadedMatches.MaxElements };
            Announce(&Model->OnMatchHistoryViewModelLoadedMatch, Added);
        }
        bool *Rank = ValueOf<bool>(Screen, "MMRDataLoaded"), *History = ValueOf<bool>(Screen, "MatchHistoryLoaded");
        const bool bHadRank = *Rank, bHadHistory = *History;
        if (!bHadRank)
            Announce(&Model->OnMMRDataLoaded, 0);
        if (bState || bFill || !bHadHistory)
            Announce(&Model->OnMatchHistoryViewModelLoadingStateChanged, 0);
        const bool bForced = !*Rank || !*History; // l'ecran n'ecoute pas : on le met a jour nous-memes
        if (bForced)
        {
            if (!*Rank)
                if (UObject* Icon = PartOf(Screen, "CompetitiveTierIconLarge"))
                {
                    int32 Tier = MyRank().Tier;
                    CallUi(Icon, "SetTier", &Tier);
                }
            *Rank = true;
            CallUi(Screen, "UpdateView", nullptr);
            *History = true;
            CallUi(Screen, "UpdateLoading", nullptr);
        }
        if (Pass < 3 || bForced)
        {
            UObject* Active = nullptr;
            CallUi(PartOf(Screen, "PageLoadingSwitcher"), "GetActiveWidget", &Active);
            AresLog("[Menu] Carriere: passage %d, modele=%s etat=%d rempli=%d rang=%d->%d historique=%d->%d force=%d, page=%s", Pass, NameOf(Model).c_str(), (int)bState, (int)bFill, (int)bHadRank, (int)*Rank, (int)bHadHistory, (int)*History, (int)bForced, NameOf(Active).c_str());
        }
        if (Pass < 3)
        {
            const FRank& Mine = MyRank();
            WriteText(PartOf(Screen, "TierVisibilityRequirementText"), std::to_wstring(Mine.RR) + L" RR   -   " + std::to_wstring(Mine.Wins) + L" V / " + std::to_wstring(Mine.Losses) + L" D");
            if (!Model->LoadedMatches.Num())
                WriteText(PartOf(Screen, "NoMatchesText"), L"AUCUNE PARTIE JOU\u00C9E");
            ShowOnly(PartOf(Screen, "MatchesContainer")); // le detail d'une partie n'existe qu'en ligne
        }
    }
}

// ---------------------------------------------------------------------------
// Boutique
// ---------------------------------------------------------------------------
static uint64 StoreDay = 0; // jour affiche, 0 si vide

static int SkinPrice(UEquippableSkinDataAsset* Skin) // 0 : ce skin ne se vend pas
{
    static const struct { const char* Tier; int Price; } Prices[] = { { "Select", 875 }, { "Deluxe", 1275 }, { "Premium", 1775 }, { "Ultra", 2475 }, { "Exclusive", 2175 } };
    const std::string Path = RefPath(Skin->ContentTier);
    for (const auto& Known : Prices)
        if (Path.find(Known.Tier) != std::string::npos)
            return Known.Price;
    return 0;
}

// Le SDK ne sait pas ajouter dans une table du jeu. Pour une table vide et un seul element, la
// forme en memoire est simple : une case, et une table de hachage de taille 1.
static void SetOnlyCost(UStoreOffer* Offer, const FGuid& Currency, int32 Price)
{
    struct FEntry { FGuid Key; int32 Value, Next, Bucket; };
    static_assert(sizeof(FEntry) == 0x1C && sizeof(Offer->Cost) == 0x50);
    uint8* Table = (uint8*)&Offer->Cost;
    FEntry* Entry = UC::FMemory::Realloc<FEntry>(nullptr, sizeof(FEntry));
    *Entry = { Currency, Price, -1, 0 };
    memset(Table, 0, 0x50);
    *(FEntry**)(Table + 0x00) = Entry;
    *(int32*)(Table + 0x08) = *(int32*)(Table + 0x0C) = 1; // nombre, capacite
    *(uint32*)(Table + 0x10) = 1;                          // case 0 occupee
    *(int32*)(Table + 0x28) = 1;
    *(int32*)(Table + 0x2C) = 128;
    *(int32*)(Table + 0x30) = -1; // aucune case libre
    *(int32*)(Table + 0x48) = 1;  // hachage : 1 entree, qui vaut 0
}

static UStoreOffer* MakeOffer(UObject* Outer, UEquippableSkinInventoryModel* Skin, const FGuid& Currency)
{
    UEquippableSkinLevelDataAsset* Level = Skin->PossibleLevels[0]->EquippableSkinLevelDataAsset;
    UStoreOffer* Offer = MakeModel<UStoreOffer>(Outer);
    UEquippableSkinLevelRewardModel* Reward = Offer ? MakeModel<UEquippableSkinLevelRewardModel>(Offer) : nullptr;
    if (!Reward)
        return nullptr;
    Reward->Amount = 1;
    Reward->DataAssetAsBaseType = Level;
    FStoreOfferReward Line{};
    Line.ItemID = Level->Uuid;
    Line.Quantity = 1;
    Line.RewardModel = Reward;
    Offer->Rewards.Add(Line);
    Offer->OfferID = Level->Uuid;
    SetOnlyCost(Offer, Currency, SkinPrice(Skin->EquippableSkinDataAsset));
    return Offer;
}

static void FillStoreUnsafe()
{
    const uint64 Day = NowTicks() / kTicksPerDay;
    if (StoreDay == Day)
        return;
    StoreDay = Day; // une seule tentative par jour
    UAresClientGameInstance* Client = MenuClient();
    UStoreViewControllerV2* Controller = Client ? Client->GetStoreViewController() : nullptr;
    UStoreViewModelV2* Model = Controller ? Controller->ViewModel : nullptr;
    UContentIndex* Index = Client && Client->InventoryManager ? Client->InventoryManager->ContentIndex : nullptr;
    if (!Model || !Index)
    {
        AresLog("[Menu] Boutique impossible: controleur=%s modele=%s", NameOf(Controller).c_str(), NameOf(Model).c_str());
        return;
    }
    FGuid Currency{};
    UCurrencyDataAsset* Points = nullptr;
    for (auto& Pair : Index->ServiceIdToCurrency)
        if (Pair.Value().DataAsset && Pair.Value().DataAsset->GetName().find("AresPoints") != std::string::npos)
        {
            Currency = Pair.Key();
            Points = Pair.Value().DataAsset;
        }

    std::vector<UEquippableSkinInventoryModel*> Sold;
    for (UEquippableInventoryModel* Weapon : Client->InventoryManager->EquippableModels)
        for (int i = 0; Weapon && i < Weapon->PossibleSkins.Num(); i++)
        {
            UEquippableSkinInventoryModel* Skin = Weapon->PossibleSkins[i];
            if (Skin && Skin->EquippableSkinDataAsset && Skin->PossibleLevels.Num() && Skin->PossibleLevels[0] && Skin->PossibleLevels[0]->EquippableSkinLevelDataAsset && SkinPrice(Skin->EquippableSkinDataAsset))
                Sold.push_back(Skin);
        }
    std::vector<UStorefrontItemDataAsset*> Bundles;
    for (auto& Pair : Index->ServiceIdToStorefrontItem)
        if (Pair.Value().DataAsset && Pair.Value().DataAsset->GetName().find("ThemeBundle") != std::string::npos)
            Bundles.push_back(Pair.Value().DataAsset);
    if (!Points || Sold.empty())
    {
        AresLog("[Menu] Boutique impossible: monnaie=%s skins=%d", NameOf(Points).c_str(), (int)Sold.size());
        return;
    }

    // Meme tirage toute la journee, comme la vraie boutique
    std::sort(Sold.begin(), Sold.end(), [](auto* A, auto* B) { return A->EquippableSkinDataAsset->GetName() < B->EquippableSkinDataAsset->GetName(); });
    std::sort(Bundles.begin(), Bundles.end(), [](auto* A, auto* B) { return A->GetName() < B->GetName(); });
    std::mt19937 Dice((unsigned)Day);
    for (size_t i = Sold.size() - 1; i > 0; i--)
        std::swap(Sold[i], Sold[Dice() % (i + 1)]);

    TArray<UStoreOffer*> Offers;
    for (size_t i = 0; i < Sold.size() && Offers.Num() < 4; i++)
    {
        UStoreOffer* Offer = MakeOffer(Model, Sold[i], Currency);
        if (!Offer)
            continue;
        Offers.Add(Offer);
        AresLog("[Menu] Boutique: %s a %d", Sold[i]->EquippableSkinDataAsset->GetName().c_str(), SkinPrice(Sold[i]->EquippableSkinDataAsset));
    }

    // Pack de la semaine : le premier dont on retrouve les skins
    const uint64 Week = Day / 7;
    UBundleViewModel* Bundle = nullptr;
    for (size_t Try = 0; Try < Bundles.size() && !Bundle; Try++)
    {
        UStorefrontItemDataAsset* Asset = Bundles[(Week + Try) % Bundles.size()];
        std::string Theme = Asset->GetName(); // StorefrontItem_XxxThemeBundle_DataAsset
        const size_t From = Theme.find("StorefrontItem_"), To = Theme.find("ThemeBundle");
        if (From == std::string::npos || To <= From + 15)
            continue;
        Theme = Theme.substr(From + 15, To - From - 15);
        std::vector<UEquippableSkinInventoryModel*> Members;
        for (UEquippableSkinInventoryModel* Skin : Sold)
            if (RefPath(Skin->EquippableSkinDataAsset->Theme).find(Theme) != std::string::npos || AssetPath(Skin->EquippableSkinDataAsset).find(Theme) != std::string::npos)
                Members.push_back(Skin);
        if (Members.empty() || !(Bundle = MakeModel<UBundleViewModel>(Model)))
            continue;
        Bundle->ID = Asset->Uuid;
        Bundle->StorefrontItemDataAsset = Asset;
        Bundle->PurchaseCurrencyDataAsset = Points;
        for (UEquippableSkinInventoryModel* Skin : Members)
            if (UBundleItemViewModel* Item = MakeModel<UBundleItemViewModel>(Bundle))
            {
                Item->BasePrice = Item->DiscountedPrice = SkinPrice(Skin->EquippableSkinDataAsset);
                Item->InventoryModel = Skin->PossibleLevels[0];
                Item->StoreOffer = MakeOffer(Item, Skin, Currency);
                Bundle->TotalBaseCost += Item->BasePrice;
                Bundle->ItemViewModels.Add(Item);
            }
        Bundle->TotalDiscountedCost = Bundle->TotalBaseCost;
        Bundle->IsValid = true;
        AresLog("[Menu] Boutique: pack %s, %d skins a %d", Theme.c_str(), Bundle->ItemViewModels.Num(), Bundle->TotalBaseCost);
    }

    Model->SetExpirationTime(MakeDate((Day + 1) * kTicksPerDay));
    Model->SetFeaturedExpirationTime(MakeDate((Week + 1) * 7 * kTicksPerDay));
    if (Bundle)
        Model->SetFeaturedThemeBundle(Bundle);
    Model->SetPersonalizedOffers(Offers);
    Model->SetIsPopulated(true);
    AresLog("[Menu] Boutique: offres=%d (skins=%d packs=%d), prete=%d", Model->PersonalizedOffers.Num(), (int)Sold.size(), (int)Bundles.size(), (int)Controller->ShouldUseCachedStoreViewModel());
}

static void TickStoreUnsafe(bool bOnPage)
{
    static uint64 Next = 0;
    if (GetTickCount64() < Next)
        return;
    Next = GetTickCount64() + 300;
    FillStoreUnsafe(); // nouveau jour
    UAresClientGameInstance* Client = MenuClient();
    UStoreViewControllerV2* Controller = Client ? Client->GetStoreViewController() : nullptr;
    UStoreViewModelV2* Model = Controller ? Controller->ViewModel : nullptr;
    if (!Model || !Model->PersonalizedOffers.Num())
        return;
    if (!Model->IsPopulated())
        Model->SetIsPopulated(true);
    if (!bOnPage)
        return;
    for (UObject* Screen : FindScreens("StoreScreenV3_C"))
    {
        UObject *Switcher = PartOf(Screen, "WidgetSwitcher_0"), *Panel = PartOf(Screen, "StorefrontPanel"), *Box = PartOf(Screen, "PlayerOffersBox");
        if (!Switcher || !Panel || !Box)
            continue;
        UObject* Active = nullptr;
        CallUi(Switcher, "GetActiveWidget", &Active);
        if (Active == Panel)
            continue;
        int32 Children = 0;
        CallUi(Box, "GetChildrenCount", &Children);
        AresLog("[Menu] Boutique: ecran sur %s, offres affichees=%d, retabli", NameOf(Active).c_str(), Children);
        if (!Children)
            CallUi(Screen, "PopulateWidgetsFromViewModel", nullptr);
        CallUi(Switcher, "SetActiveWidget", &Panel);
    }
}

// ---------------------------------------------------------------------------
// Appels depuis MainMenu.inl. Une page qui echoue est coupee, le reste du menu continue.
// ---------------------------------------------------------------------------
static void FillMenuPages()
{
    if (!RunGuarded(FillChromasUnsafe))
        AresLog("[Menu] ERREUR : images des armes");
    if (!RunGuarded(FillItemsUnsafe))
        AresLog("[Menu] ERREUR : objets");
    PlayedMatches = ReadMatches();
    if (!RunGuarded(FillStoreUnsafe))
        AresLog("[Menu] ERREUR : Boutique");
}

static void TickMenuPages(uint8 Page)
{
    static bool bCareerBroken = false, bStoreBroken = false, bItemsBroken = false;
    static uint8 Last = 0xFF;
    if (!bItemsBroken && Page != Last && !RunGuarded(OwnEverythingUnsafe)) // au cas ou le jeu les reverrouille
    {
        bItemsBroken = true;
        AresLog("[Menu] ERREUR : objets coupes");
    }
    Last = Page;
    if (!bCareerBroken && Page == (uint8)EAresMainMenuTopNavigationState::Profile && !RunGuarded(TickCareerUnsafe))
    {
        bCareerBroken = true;
        AresLog("[Menu] ERREUR : Carriere coupee");
    }
    if (!bStoreBroken && !RunGuarded(Page == (uint8)EAresMainMenuTopNavigationState::Store ? +[] { TickStoreUnsafe(true); } : +[] { TickStoreUnsafe(false); }))
    {
        bStoreBroken = true;
        AresLog("[Menu] ERREUR : Boutique coupee");
    }
}

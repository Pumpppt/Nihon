// Inclus par MatchFlow.cpp, apres AgentSelect.inl : essai du vrai menu principal, cote client.
//
// La DLL ouvre la carte du menu (MainMenuV2) en local, avant l'ecran d'agent. Le menu est
// fait pour des services en ligne absents ici : il peut rester vide ou planter. D'ou
// Ares_Menu.txt, a cote du jeu :
//   absent, "1" ou "ok"  le menu est essaye
//   "essai"              ecrit juste avant l'ouverture. S'il est encore la au lancement
//                        suivant, le jeu s'est arrete dans le menu : on ne l'ouvre plus
//   "0"                  menu coupe
// Entree (ou le bouton Jouer, s'il repond) passe au choix de l'agent.
#include <fstream>

static const char* kMenuFile = "Ares_Menu.txt";
static std::atomic<int> MenuStage{ 0 }; // 0 ferme, 1 ouvert, 2 fini
static std::atomic<bool> bMenuShown{ false };
static bool bMenuPlay = false;
static DWORD MenuThread = 0;

static void WriteMenuFile(const char* Text)
{
    std::ofstream(kMenuFile, std::ios::trunc) << Text << std::endl;
}

static UFunction::FNativeFuncPtr JoinMatchmakingOG = nullptr;
static void JoinMatchmaking(void* Context, void* Stack, void* Result)
{
    AresLog("[Menu] bouton Jouer");
    bMenuPlay = true;
    JoinMatchmakingOG(Context, Stack, Result); // lit aussi les parametres du blueprint
}

// Le blueprint du menu se renvoie lui-meme a l'ecran Init (OpenLevel) quand le Riot Client
// n'est pas connecte, ce qui est toujours le cas ici. C'est son seul appel a OpenLevel : on
// ignore celui-la, et seulement pendant que la DLL a ouvert le menu.
static bool SkipOpenLevelParams(void* Stack)
{
    __try
    {
        alignas(16) uint8 World[0x10] = {}, Name[0x20] = {}, Absolute[0x10] = {}, Options[0x20] = {};
        StepParam(Stack, World);
        StepParam(Stack, Name);
        StepParam(Stack, Absolute);
        StepParam(Stack, Options);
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

static UFunction::FNativeFuncPtr OpenLevelOG = nullptr;
static void OpenLevelInMenu(void* Context, void* Stack, void* Result)
{
    UObject* Caller = MenuStage == 1 && CodeOf(Stack) ? *(UObject**)(__int64(Stack) + 0x18) : nullptr;
    if (Caller && Caller->Class->GetName() == "MainMenuPlayerController_C")
    {
        uint8* Start = CodeOf(Stack);
        if (SkipOpenLevelParams(Stack))
        {
            AresLog("[Menu] renvoi vers l'ecran d'erreur ignore");
            return;
        }
        CodeOf(Stack) = Start;
        AresLog("[Menu] renvoi vers l'ecran d'erreur: parametres illisibles, laisse passer");
    }
    OpenLevelOG(Context, Stack, Result);
}

static BOOL CALLBACK FindGameWindow(HWND Window, LPARAM Out)
{
    DWORD Process = 0;
    const DWORD Thread = GetWindowThreadProcessId(Window, &Process);
    char Name[64] = {};
    GetClassNameA(Window, Name, sizeof(Name));
    if (Process != GetCurrentProcessId() || strcmp(Name, "UnrealWindow") != 0)
        return TRUE;
    *(DWORD*)Out = Thread;
    return FALSE;
}

// Launch.cpp : vrai si le menu peut etre essaye.
bool PrepareMenu()
{
    std::string Text;
    std::ifstream(kMenuFile) >> Text;
    if (Text == "essai")
    {
        AresLog("[Menu] le jeu s'est arrete dans le menu la derniere fois: menu coupe (effacer %s pour reessayer)", kMenuFile);
        WriteMenuFile("0");
        return false;
    }
    if (Text == "0")
    {
        AresLog("[Menu] coupe par %s", kMenuFile);
        return false;
    }
    EnumWindows(FindGameWindow, (LPARAM)&MenuThread);
    if (!MenuThread)
    {
        AresLog("[Menu] fenetre du jeu introuvable: menu saute");
        return false;
    }
    const bool bPlay = ReplaceNative(UPartyViewController::StaticClass(), "JoinMatchmaking", JoinMatchmaking, JoinMatchmakingOG);
    const bool bStay = ReplaceNative(UGameplayStatics::StaticClass(), "OpenLevel", OpenLevelInMenu, OpenLevelOG);
    AresLog("[Menu] pret, bouton Jouer suivi=%d, renvoi suivi=%d", (int)bPlay, (int)bStay);
    WriteMenuFile("essai");
    MenuStage = 1;
    return true;
}

static bool InViewport(UObject* Widget)
{
    bool bShown = false;
    if (Widget)
        CallUi(Widget, "IsInViewport", &bShown);
    return bShown;
}

// Le catalogue (armes, skins, agents...) est normalement construit apres la connexion en ligne.
// Vide, il laisse la page Agents vide et fait planter Carriere, qui lit le skin equipe d'une
// arme sans verifier qu'elle existe. Le jeu sait le construire avec ses seuls fichiers.
static void FillMenuCatalogUnsafe()
{
    UWorld* World = UWorld::GetWorld();
    UAresGameInstance* Game = World->OwningGameInstance ? World->OwningGameInstance->Cast<UAresGameInstance>() : nullptr;
    UAresClientGameInstance* Client = Game ? Game->ClientGameInstance : nullptr;
    UInventoryManager* Inventory = Client ? Client->InventoryManager : nullptr;
    if (!Inventory || !Inventory->ContentIndex || !Inventory->ContentIndex->bContentInitialized)
    {
        AresLog("[Menu] catalogue impossible: inventaire=%s index=%s", NameOf(Inventory).c_str(), NameOf(Inventory ? Inventory->ContentIndex : nullptr).c_str());
        return;
    }
    const uint64 Start = GetTickCount64();
    if (!Inventory->EquippableModels.Num() && !Inventory->CharacterModels.Num())
        Inventory->BuildInitialCatalog();

    int Unlocked = 0, Skins = 0; // tous les agents sont disponibles sur ce serveur prive
    const std::vector<UCharacterDataAsset*> Agents = GetAgents();
    for (UCharacterInventoryModel* Item : Inventory->CharacterModels)
        if (Item && std::find(Agents.begin(), Agents.end(), Item->CharacterDataAsset) != Agents.end())
        {
            Item->bIsEnabled = Item->bIsOwned = true;
            ++Unlocked;
        }
    for (UEquippableInventoryModel* Item : Inventory->EquippableModels) // skin d'origine de chaque arme
    {
        if (!Item || !Item->EquippableDataAsset)
            continue;
        const std::string Default = Item->EquippableDataAsset->DefaultSkin.ObjectID.AssetPathName.GetRawString();
        for (UEquippableSkinInventoryModel* Skin : Item->PossibleSkins)
            if (!Item->EquippedSkin && Skin && Skin->EquippableSkinDataAsset && UKismetSystemLibrary::GetPathName(Skin->EquippableSkinDataAsset->Class).ToString() == Default)
                Item->EquippedSkin = Skin;
        Skins += Item->EquippedSkin != nullptr;
    }
    AresLog("[Menu] catalogue en %llu ms: armes=%d (skin pose sur %d) agents=%d disponibles=%d contrats=%d contratsV2=%d", GetTickCount64() - Start, Inventory->EquippableModels.Num(), Skins, Inventory->CharacterModels.Num(),
        Unlocked, Inventory->ContentIndex->ServiceIdToContract.Num(), Inventory->ContentIndex->ServiceIdToContractV2.Num());
}

#include "MenuPages.inl"

static void TickMenuUnsafe()
{
    static uint64 ArrivedAt = 0;
    static int Step = 0;
    static bool bSaved = false;
    UWorld* World = UWorld::GetWorld();
    if (!World || World->GetName().find("MainMenu") == std::string::npos)
    {
        if (ArrivedAt && World) // le jeu est reparti : inutile d'attendre
        {
            AresLog("[Menu] le jeu a quitte le menu pour %s apres %llu ms, passage au choix d'agent", World->GetName().c_str(), GetTickCount64() - ArrivedAt);
            WriteMenuFile("0");
            MenuStage = 2;
        }
        return;
    }
    const uint64 Now = GetTickCount64();
    APlayerController* Local = UGameplayStatics::GetPlayerController(World, 0);
    if (!Local)
        return;
    if (!ArrivedAt)
    {
        ArrivedAt = Now;
        AresLog("[Menu] carte ouverte: %s, joueur=%s, mode=%s", World->GetName().c_str(), NameOf(Local).c_str(), NameOf(World->AuthorityGameMode).c_str());
        TappedKey(VK_RETURN); // oublie un appui d'avant l'ouverture
        LoadContentIndex(); // seulement ici : charger des fiches hors du fil du jeu le fait planter
        if (!RunGuarded(FillMenuCatalogUnsafe))
            AresLog("[Menu] ERREUR : catalogue incomplet, Carriere peut encore planter");
        else
            FillMenuPages();
    }
    const uint64 Age = Now - ArrivedAt;
    ABaseMainMenuPlayerController* PC = Local->IsA(ABaseMainMenuPlayerController::StaticClass()) ? (ABaseMainMenuPlayerController*)Local : nullptr;

    if (PC && Step == 0 && Age > 1500) // le jeu a eu le temps de creer l'ecran lui-meme
    {
        Step = 1;
        AresLog("[Menu] par le jeu: ecran=%s affiche=%d modele=%s controleur=%s classe=%s", NameOf(PC->MainMenuMasterWidget).c_str(), (int)InViewport(PC->MainMenuMasterWidget), NameOf(PC->ViewModel).c_str(),
            NameOf(PC->ViewController).c_str(), NameOf((UClass*)PC->MainMenuMasterWidgetClass).c_str());
        if (!PC->MainMenuMasterWidget && PC->ViewModel && PC->ViewController)
        {
            struct { UObject* World; UClass* Type; APlayerController* Owner; UObject* Made; } Create{ PC, (UClass*)PC->MainMenuMasterWidgetClass, PC, nullptr };
            if (Create.Type)
                CallUi(WidgetLibrary(), "Create", &Create);
            PC->MainMenuMasterWidget = (UMainMenuMasterWidget*)Create.Made;
            if (Create.Made)
            {
                struct { UObject* Model; UObject* Controller; } Context{ PC->ViewModel, PC->ViewController };
                CallUi(Create.Made, "SetViewContext", &Context);
            }
        }
        if (PC->MainMenuMasterWidget && !InViewport(PC->MainMenuMasterWidget))
        {
            int32 Order = 0;
            CallUi(PC->MainMenuMasterWidget, "AddToViewport", &Order);
        }
    }
    else if (PC && Step == 1 && Age > 2500)
    {
        Step = 2;
        if (InViewport(PC->MainMenuMasterWidget))
        {
            SetMenuInput(PC, PC->MainMenuMasterWidget);
            bMenuShown = true;
        }
        AresLog("[Menu] ecran %s", bMenuShown ? "affiche, Entree pour jouer" : "ABSENT, passage au choix d'agent");
    }

    if (PC && bMenuShown && PC->ViewModel) // onglet JOUER : sa file d'attente en ligne n'existe pas ici
    {
        uint8 Page = 0;
        CallUi(PC->ViewModel, "GetNavigationState", &Page);
        static uint8 Last = 0xFF;
        if (Page != Last)
            AresLog("[Menu] page %d", (int)Page);
        Last = Page;
        TickMenuPages(Page);
        if (Page == (uint8)EAresMainMenuTopNavigationState::PlayFlow)
            bMenuPlay = true;
    }

    if (!bSaved && Age > 15000) // il tient : quitter le jeu ici n'est plus pris pour un plantage
    {
        bSaved = true;
        WriteMenuFile("ok");
        AresLog("[Menu] stable depuis 15 s");
    }
    if (bMenuPlay || TappedKey(VK_RETURN) || (Age > 6000 && !bMenuShown))
    {
        AresLog("[Menu] vers le choix d'agent apres %llu s", Age / 1000);
        WriteMenuFile("ok");
        MenuStage = 2;
    }
}

// Launch.cpp, a chaque appel de fonction Unreal : sert d'horloge, le menu n'a pas de reseau.
void TickMenu()
{
    static bool bInside = false;
    static uint64 Next = 0;
    if (MenuStage != 1 || GetCurrentThreadId() != MenuThread || bInside || GetTickCount64() < Next)
        return;
    bInside = true;
    Next = GetTickCount64() + 50;
    if (!RunGuarded(TickMenuUnsafe))
    {
        AresLog("[Menu] ERREUR : menu abandonne");
        WriteMenuFile("0");
        MenuStage = 2;
    }
    bInside = false;
}

int GetMenuStage() { return MenuStage; }
bool IsMenuShown() { return bMenuShown; }
void CloseMenu() // la carte ne s'est jamais ouverte
{
    AresLog("[Menu] aucune reponse du menu: coupe");
    WriteMenuFile("0");
    MenuStage = 2;
}

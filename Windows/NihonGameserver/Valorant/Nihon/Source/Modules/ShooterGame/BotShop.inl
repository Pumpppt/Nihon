// Inclus par Bots.inl. Armes des bots (et degats du joueur), achats selon leurs credits.

struct FGunInfo
{
    const char* Class;     // sans _C
    const wchar_t* Effect; // effet de tir, sous /Game/Equippables/Guns/
    bool bPrimary;
    int32 Price; // si la boutique ne le donne pas
    float Damage, Head;    // corps de pres, multiplicateur a la tete
    float Range, Far;      // distance efficace, part des degats tres loin
    uint64 Interval;       // ms entre deux balles
    int Burst, Mag;
    uint64 Reload;
};
static const FGunInfo Guns[] = {
    { "BasePistol", L"Sidearms/BasePistol/FXC_BasePistol_Fire", false, 0, 26, 3.f, 2000, .85f, 170, 3, 12, 1750 },
    { "SawedOffShotgun", L"Sidearms/Slim/FXC_SawedOffShotgun_Fire", false, 200, 90, 1.5f, 700, .1f, 350, 1, 2, 1750 },
    { "AutomaticPistol", L"Sidearms/AutoPistol/FXC_AutoPistol_Fire", false, 400, 26, 3.f, 1500, .65f, 90, 4, 13, 1500 },
    { "LugerPistol", L"Sidearms/Luger/FXC_LugerPistol_Fire", false, 500, 30, 3.5f, 2800, .85f, 180, 3, 15, 1500 },
    { "RevolverPistol", L"Sidearms/Revolver/FXC_RevolverPistol_Fire", false, 800, 55, 2.9f, 3000, .9f, 300, 2, 6, 2250 },
    { "Vector", L"SubMachineGuns/Vector/FXC_Vector_Fire", true, 1000, 27, 2.5f, 1800, .8f, 65, 6, 20, 2250 },
    { "SubMachineGun_MP5", L"SubMachineGuns/MP5/FXC_SubMachineGun_MP5_Fire", true, 1600, 26, 3.f, 2200, .8f, 78, 5, 30, 2250 },
    { "PumpShotgun", L"Shotguns/PumpShotgun/FXC_PumpShotgun_Fire", true, 900, 110, 1.3f, 900, .1f, 900, 1, 5, 2500 },
    { "AutomaticShotgun", L"Shotguns/AutoShotgun/FXC_AutoShotgun_Fire", true, 1500, 85, 1.3f, 900, .1f, 300, 2, 7, 2200 },
    { "AssaultRifle_Burst", L"Rifles/Burst/FXC_Burst_Automatic_Fire", true, 2100, 35, 3.3f, 3000, 1.f, 110, 3, 24, 2500 },
    { "DMR", L"SniperRifles/DMR/FXC_DMR_Fire", true, 2400, 65, 3.f, 5000, 1.f, 220, 1, 12, 2500 },
    { "AssaultRifle_ACR", L"Rifles/Carbine/FXC_Carbine_Fire", true, 2900, 39, 4.f, 3500, .8f, 91, 4, 30, 2500 },
    { "AssaultRifle_AK", L"Rifles/AK/FXC_AK_Fire", true, 2900, 39, 4.f, 4000, 1.f, 103, 4, 25, 2500 },
    { "LeverSniperRifle", L"SniperRifles/Leversniper/FXC_LeverSniperRifle_Fire", true, 1100, 101, 2.f, 6000, 1.f, 1000, 1, 5, 2500 },
    { "BoltSniper", L"SniperRifles/Boltsniper/FXC_BoltSniper_Fire", true, 4500, 150, 1.7f, 6000, 1.f, 1700, 1, 5, 3700 },
    { "LightMachineGun", L"HvyMachineGuns/LMG/FXC_LightMachineGun_Fire", true, 1600, 30, 2.4f, 2500, .85f, 95, 8, 50, 3250 },
    { "HeavyMachineGun", L"HvyMachineGuns/HMG/FXC_HeavyMachineGun_Fire", true, 3200, 38, 2.5f, 3000, .85f, 80, 9, 100, 5000 },
};

// Nom d'une arme en jeu ou d'une classe : "AssaultRifle_AK_C_2147480782".
static const FGunInfo* FindGun(const std::string& Name)
{
    for (const FGunInfo& Gun : Guns)
        if (Name.find(std::string(Gun.Class) + "_C") == 0)
            return &Gun;
    return nullptr;
}

static float GunDamage(const FGunInfo& Gun, float Distance)
{
    if (Distance <= Gun.Range)
        return Gun.Damage;
    return Gun.Damage * max(Gun.Far, 1.f - (1.f - Gun.Far) * (Distance - Gun.Range) / Gun.Range);
}

struct FShopGun { const FGunInfo* Info; UClass* Class; int32 Price; };
static std::vector<FShopGun> ShopGuns;

static void LoadShopGuns(AShooterGameState* GameState)
{
    if (!ShopGuns.empty())
        return;
    std::vector<UAresPurchasable*> Entries;
    if (UAresStore* Store = GameState->GetAresStore())
    {
        FPurchasableList List = Store->GetPurchasables();
        for (UAresPurchasable* Entry : List.Purchasables)
            Entries.push_back(Entry);
    }
    if (Entries.empty())
        for (UAresPurchasableEquippable* Entry : GetObjectsOfClass<UAresPurchasableEquippable>())
            Entries.push_back(Entry);
    std::string Text;
    for (UAresPurchasable* Entry : Entries)
    {
        UAresPurchasableEquippable* Item = Entry ? Entry->Cast<UAresPurchasableEquippable>() : nullptr;
        UClass* Class = Item ? (UClass*)Item->EquippableClass : nullptr;
        const FGunInfo* Info = Class ? FindGun(Class->GetName()) : nullptr;
        bool bKnown = !Info;
        for (FShopGun& Other : ShopGuns)
            bKnown |= Other.Info == Info;
        if (bKnown)
            continue;
        ShopGuns.push_back({ Info, Class, Item->Cost > 0 ? Item->Cost : Info->Price });
        Text += " " + std::string(Info->Class) + "=" + std::to_string(ShopGuns.back().Price);
    }
    AresLog("[Credits] armes en vente pour les bots (%d):%s", (int)ShopGuns.size(), Text.c_str());
}

static bool TryBuyGun(FBotWallet& Wallet, const char* Name, int32 Budget)
{
    for (FShopGun& Gun : ShopGuns)
    {
        if (strcmp(Gun.Info->Class, Name) != 0)
            continue;
        if (Gun.Price > min(Budget, Wallet.Money))
            return false;
        (Gun.Info->bPrimary ? Wallet.Primary : Wallet.Secondary) = Gun.Class;
        Wallet.Money -= Gun.Price;
        return true;
    }
    return false;
}

// Essaie une liste dans un ordre tire au hasard.
static bool TryBuyOne(FBotWallet& Wallet, std::vector<const char*> Names, int32 Budget)
{
    while (!Names.empty())
    {
        const size_t Pick = rand() % Names.size();
        if (TryBuyGun(Wallet, Names[Pick], Budget))
            return true;
        Names.erase(Names.begin() + Pick);
    }
    return false;
}

static void BuyShield(FBotWallet& Wallet, int32 Budget)
{
    const int32 Money = min(Budget, Wallet.Money);
    if (Wallet.Shield < 50.f && Money >= 1000)
    {
        Wallet.Shield = 50.f;
        Wallet.Money -= 1000;
    }
    else if (Wallet.Shield < 25.f && Money >= 400)
    {
        Wallet.Shield = 25.f;
        Wallet.Money -= 400;
    }
}

enum class EBuy { Pistol, Eco, Force, Full };

// Decision prise en equipe, comme de vrais joueurs : tout le monde achete ou tout le monde economise.
static EBuy PlanBuy(AShooterGameState* GameState, int Count)
{
    if (IsPistolRound(GameState->RoundNumber))
        return EBuy::Pistol;
    int Ready = 0;
    int32 Money = 0;
    for (int i = 0; i < Count; i++)
    {
        Ready += Wallets[i].Primary || Wallets[i].Money >= 3300;
        Money += Wallets[i].Money;
    }
    bool bLast = GameState->RoundNumber == kHalfRounds - 1; // les credits seront perdus
    for (FAresTeamInfo& Info : GameState->TeamComponents)
        bLast |= Info.Wins >= kWinsNeeded - 1;
    if (Ready * 2 > Count)
        return EBuy::Full;
    if (bLast)
        return EBuy::Force;
    const int Streak = LossStreak[TeamIndex(FindTeam(GameState, BotRole()))];
    if (Money / max(1, Count) >= 2000 && (Streak == 0 || Random(0.f, 1.f) < 0.3f)) // apres une victoire, on garde la pression
        return EBuy::Force;
    return EBuy::Eco;
}

static void BuyForBot(AShooterGameState* GameState, int Index, EBuy Buy)
{
    FBotWallet& Wallet = Wallets[Index];
    const int32 Before = Wallet.Money;
    const float Roll = Random(0.f, 1.f);
    if (Buy == EBuy::Pistol)
    {
        if (Roll < 0.35f)
            TryBuyGun(Wallet, "LugerPistol", 800);
        else if (Roll < 0.6f)
            TryBuyGun(Wallet, "AutomaticPistol", 800);
        else if (Roll < 0.72f)
            TryBuyGun(Wallet, "RevolverPistol", 800);
        else if (Roll < 0.82f)
            TryBuyGun(Wallet, "SawedOffShotgun", 800);
        BuyShield(Wallet, Wallet.Money);
    }
    else if (Buy == EBuy::Eco)
    {
        // Ne depense que ce qui laisse un achat complet la manche suivante.
        const int Streak = LossStreak[TeamIndex(FindTeam(GameState, BotRole()))];
        const int32 Spare = Wallet.Money + LossReward(Streak + 1) - 3900;
        if (!Wallet.Primary && !Wallet.Secondary)
            TryBuyOne(Wallet, { "RevolverPistol", "LugerPistol", "SawedOffShotgun", "AutomaticPistol" }, Spare);
        BuyShield(Wallet, Spare - (Before - Wallet.Money));
    }
    else
    {
        if (!Wallet.Primary && Buy == EBuy::Full)
        {
            bool bDone = Wallet.Money >= 5500 && Roll < 0.15f && TryBuyGun(Wallet, "BoltSniper", 9000);
            if (!bDone && Wallet.Money >= 4200 && Roll > 0.94f)
                bDone = TryBuyGun(Wallet, "HeavyMachineGun", 9000);
            if (!bDone)
                bDone = TryBuyOne(Wallet, { "AssaultRifle_AK", "AssaultRifle_ACR" }, 9000);
        }
        if (!Wallet.Primary) // force, ou pas assez pour un fusil : garde de quoi prendre un bouclier
        {
            const int32 Budget = Wallet.Money - 400;
            if (!TryBuyOne(Wallet, { "SubMachineGun_MP5", "AssaultRifle_Burst", "DMR", "AutomaticShotgun", "LightMachineGun" }, Budget)
                && !TryBuyOne(Wallet, { "Vector", "PumpShotgun", "LeverSniperRifle" }, Budget) && !Wallet.Secondary)
                TryBuyOne(Wallet, { "RevolverPistol", "LugerPistol" }, Wallet.Money);
        }
        BuyShield(Wallet, Wallet.Money);
    }
    static const char* Plans[] = { "pistolets", "economie", "achat force", "achat complet" };
    AresLog("[Credits] bot %d (%s): %d -> %d, arme=%s, bouclier=%.0f", Index, Plans[(int)Buy], Before, Wallet.Money, NameOf(Wallet.Primary ? Wallet.Primary : Wallet.Secondary).c_str(), Wallet.Shield);
}

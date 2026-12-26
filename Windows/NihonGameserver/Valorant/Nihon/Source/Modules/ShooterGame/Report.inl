// Rapport de combat affiche a la mort, inclus par Abilities.inl.
//
// Le panneau existe dans le jeu (CombatReportHUDElement), et lit CombatReportComponent.Rounds,
// que le serveur d'origine remplissait. Ici le GS y note chaque coup echange avec les bots.

// Tableau du moteur agrandi sur place : ses cases se deplacent sans copie, et une case neuve
// est a zero (tableaux vides, pointeurs nuls). La memoire vient de l'allocateur du jeu.
template <typename T>
static T& GrowArray(TArray<T>& Array)
{
    struct FRaw { T* Data; int32 Num, Max; };
    FRaw& Raw = (FRaw&)Array;
    if (Raw.Num >= Raw.Max)
    {
        Raw.Max = Raw.Num + 4;
        Raw.Data = (T*)UC::FMemory::Realloc(Raw.Data, sizeof(T) * Raw.Max, 0);
    }
    T& Fresh = Raw.Data[Raw.Num++];
    memset((void*)&Fresh, 0, sizeof(T));
    return Fresh;
}

static FCharacterCombatReport* ReportOf(AShooterPlayerController* PC, bool bCreate)
{
    AShooterPlayerState* State = GetShooterState(PC);
    AOwnerExclusivePlayerInfo* Info = State ? State->PlayerInfo : nullptr;
    UCombatReportComponent* Component = Info ? Info->CombatReportComponent : nullptr;
    static bool bTold = false;
    if (!Component)
    {
        if (!bTold)
            AresLog("[Rapport] indisponible: fiche=%s composant=None", NameOf(Info).c_str());
        bTold = true;
        return nullptr;
    }
    const int32 Round = GetGameState()->RoundNumber;
    static std::unordered_map<UObject*, int32> Last; // manche en cours de chaque fiche
    auto It = Last.find(Component);
    const bool bNew = It == Last.end() || It->second != Round;
    if (It == Last.end())
    {
        Component->SetIsReplicated(true);
        AresLog("[Rapport] pret: %s", NameOf(Component).c_str());
    }
    if (bNew && !bCreate)
        return nullptr;
    FRoundReports* Found = nullptr;
    for (int i = 0; i < Component->Rounds.Num(); i++)
        if (Component->Rounds[i].RoundNum == Round)
            Found = &Component->Rounds[i];
    if (!Found)
    {
        Found = &GrowArray(Component->Rounds);
        Found->RoundNum = Round;
    }
    if (bNew) // nouvelle partie : le meme numero peut deja servir
        *(int32*)(__int64(&Found->Reports) + 8) = 0;
    Last[Component] = Round;
    if (!Found->Reports.Num())
        GrowArray(Found->Reports).RoundNumber = Round;
    Info->ForceNetUpdate();
    return &Found->Reports[Found->Reports.Num() - 1];
}

static void Stamp(FRoundTimestamp& Time) { Time.GameTime = UGameplayStatics::GetTimeSeconds(UWorld::GetWorld()); }

static void ReportDamage(AShooterPlayerController* PC, APlayerState* Enemy, bool bDealt, float Damage, int Zone, UObject* Weapon, bool bKill)
{
    AShooterPlayerState* Other = Enemy ? Enemy->Cast<AShooterPlayerState>() : nullptr;
    FCharacterCombatReport* Report = Other && Damage > 0.f ? ReportOf(PC, true) : nullptr;
    if (!Report)
        return;
    Stamp(Report->LastInteractionTime);
    FParticipantInteractions* Row = nullptr;
    for (int i = 0; i < Report->Interactions.Num(); i++)
        if (Report->Interactions[i].ParticipantInfo == Other)
            Row = &Report->Interactions[i];
    if (!Row)
    {
        Row = &GrowArray(Report->Interactions);
        Row->ParticipantInfo = Other;
    }
    Stamp(Row->LastInteractionTime);
    (bDealt ? Row->DamageDealt : Row->DamageRecieved) += Damage;
    ++(bDealt ? Row->HitsDealt : Row->HitsRecieved);
    if (bKill && bDealt)
    {
        Row->bDidKill = true;
        Row->ParticipantsKillerState = GetShooterState(PC);
    }
    if (bKill && !bDealt)
        Row->bWasKiller = true;

    // Une ligne par arme a la suite ; le panneau affiche l'icone de la derniere recue.
    TArray<FCombatInteraction>& Shots = bDealt ? Row->DealtIteractions : Row->ReceivedInteractions;
    UClass* Type = FindDamageType(Weapon);
    FCombatInteraction* Shot = Shots.Num() ? &Shots[Shots.Num() - 1] : nullptr;
    if (!Shot || (UClass*)Shot->DamageType != Type)
    {
        Shot = &GrowArray(Shots);
        *(UClass**)&Shot->DamageType = Type;
        Stamp(Shot->StartTime);
    }
    Stamp(Shot->EndTime);
    if (Zone < 0) // un sort ne vise pas une partie du corps
        return;
    FRegionalDamageInteraction* Part = nullptr;
    for (int i = 0; i < Shot->RegionalDamageInteractions.Num(); i++)
        if ((int)Shot->RegionalDamageInteractions[i].Region == Zone)
            Part = &Shot->RegionalDamageInteractions[i];
    if (!Part)
    {
        Part = &GrowArray(Shot->RegionalDamageInteractions);
        Part->Region = (EAresRegionalDamage)Zone;
    }
    ++Part->Hits;
    Part->Damage += Damage;
    Part->bIsKill |= bKill;
}

static void ReportDeath(AShooterPlayerController* PC)
{
    FCharacterCombatReport* Report = ReportOf(PC, true);
    if (!Report)
        return;
    Report->DeathDetails.bDied = true;
    if (PC->CachedShooterCharacter)
        Report->DeathDetails.DeathLocation = PC->CachedShooterCharacter->K2_GetActorLocation();
    Stamp(Report->DeathDetails.DeathTime);
    for (int i = 0; i < Report->Interactions.Num(); i++)
    {
        const FParticipantInteractions& Row = Report->Interactions[i];
        AresLog("[Rapport] %s: donne %.0f (%d), recu %.0f (%d), tue=%d, tueur=%d", NameOf(Row.ParticipantInfo).c_str(), Row.DamageDealt, Row.HitsDealt, Row.DamageRecieved, Row.HitsRecieved, (int)Row.bDidKill, (int)Row.bWasKiller);
    }
}

// --- Client ----------------------------------------------------------------------------------
// Le panneau se remplit quand les chiffres arrivent, si le personnage est mort a cet instant.
// L'ordre des deux n'est pas garanti : on le rafraichit nous-memes juste apres la mort.
static void ClientReportUnsafe()
{
    static uint64 Next = 0, Refresh[3] = {};
    static bool bWasDead = false;
    static FKept Panel;
    const uint64 Now = GetTickCount64();
    if (Now < Next)
        return;
    Next = Now + 50;
    UWorld* World = UWorld::GetWorld();
    APlayerController* Local = World && World->GameState ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    AShooterCharacter* Character = PC && PC->Pawn ? PC->Pawn->Cast<AShooterCharacter>() : nullptr;
    if (!Character || !Character->DamageHandler || IsDrone(Character))
        return;
    bool bDead = false;
    for (UDamageSectionComponent* Section : Character->DamageHandler->DamageSections)
        if (Section && Section->Type == EDamageSectionType::Health)
            bDead = Section->Life > 0.f && Section->Life <= 1.f; // valeur reservee par Hurt
    if (bDead && !bWasDead)
    {
        Refresh[0] = Now + 150;
        Refresh[1] = Now + 600;
        Refresh[2] = Now + 1500;
    }
    if (!bDead && bWasDead)
        Refresh[0] = Refresh[1] = Refresh[2] = 0;
    bWasDead = bDead;
    for (uint64& Due : Refresh)
    {
        if (!Due || Now < Due)
            continue;
        Due = 0;
        UObject* Element = Panel.Get();
        if (!Element || !ReadIf(Element, "HUDModel"))
        {
            Element = nullptr;
            for (UUserWidget* Widget : GetObjectsOfClass<UUserWidget>())
                if (Widget->Class->GetName() == "CombatReportHUDElement_C" && Widget->GetName().find("Default__") != 0 && ReadIf(Widget, "HUDModel"))
                    Element = Widget;
            Panel = FKept(Element);
        }
        if (Element)
            CallSimple(Element, "UpdateCombatReport");
        AShooterPlayerState* State = GetShooterState(PC);
        AOwnerExclusivePlayerInfo* Info = State ? State->PlayerInfo : nullptr;
        UCombatReportComponent* Component = Info ? Info->CombatReportComponent : nullptr;
        const int Rounds = Component ? Component->Rounds.Num() : -1;
        const FRoundReports* Latest = Rounds > 0 ? &Component->Rounds[Rounds - 1] : nullptr;
        const int Rows = Latest && Latest->Reports.Num() ? Latest->Reports[Latest->Reports.Num() - 1].Interactions.Num() : -1;
        UObject* Inner = ReadIf(Element, "CombatReportWidget2");
        const uint8* Shown = ValueOf<uint8>(Inner, "Visibility");
        const uint8* Outer = ValueOf<uint8>(Element, "Visibility");
        static int Lines = 0;
        if (Lines++ < 60)
            AresLog("[Rapport] client: panneau=%s visibilite=%d/%d fiche=%s manches=%d derniere=%d lignes=%d", NameOf(Element).c_str(), Outer ? *Outer : -1, Shown ? *Shown : -1, NameOf(Info).c_str(), Rounds, Latest ? Latest->RoundNum : -1, Rows);
    }
}

static void ClientReport() // MatchFlow.cpp
{
    static bool bBroken = false;
    if (!bBroken && !RunGuarded(ClientReportUnsafe))
    {
        bBroken = true;
        AresLog("[Rapport] ERREUR : affichage coupe");
    }
}
// Inclus par MatchFlow.cpp, avant AgentSelect.inl : partie classee, cote client.
//
// Chaque joueur garde son propre rang dans Ares_Rang.txt, a cote du jeu. A la fin d'une partie
// (13 manches), le client calcule ses RR, les enregistre et affiche son rang avec les vraies
// icones du jeu. Rien n'est envoye a Riot : ce rang n'existe que sur ce serveur prive.
#include "RankRules.h"
#include <fstream>

static const char* kRankFile = "Ares_Rang.txt";

static FRank& MyRank()
{
    static FRank Rank;
    static bool bLoaded = false;
    if (!bLoaded)
    {
        bLoaded = true;
        std::string Text;
        std::ifstream File(kRankFile);
        const bool bFound = File.is_open();
        std::getline(File, Text);
        const bool bGood = ReadRank(Text, Rank);
        if (bFound && !bGood) // on garde l'original au lieu de l'ecraser a la prochaine partie
        {
            File.close();
            CopyFileA(kRankFile, "Ares_Rang_illisible.txt", FALSE);
        }
        AresLog("[Classe] rang %s: niveau=%d RR=%d victoires=%d defaites=%d", bGood ? "lu" : bFound ? "illisible, remis a zero" : "nouveau", Rank.Tier, Rank.RR, Rank.Wins, Rank.Losses);
    }
    return Rank;
}

static void SaveRank() // fichier provisoire puis remplacement : jamais de rang a moitie ecrit
{
    const std::string Temp = std::string(kRankFile) + ".tmp";
    bool bWritten = false;
    {
        std::ofstream File(Temp, std::ios::trunc);
        File << WriteRank(MyRank()) << std::endl;
        bWritten = File.good();
    }
    if (!bWritten || !MoveFileExA(Temp.c_str(), kRankFile, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        AresLog("[Classe] ERREUR : rang non enregistre (%lu)", GetLastError());
}

static UTexture* RankIcon(int Tier)
{
    static FKept Kept;
    static int Last = -1;
    if (Last != Tier || !Kept.Get())
    {
        if (Last == Tier) // deja introuvable
            return nullptr;
        Last = Tier;
        const std::wstring Name = L"TX_CompetitiveTier_Large_" + std::to_wstring(Tier);
        Kept = FKept(FindObject<UTexture>(L"/Game/UI/Shared/Competitive/CompetitiveTiers/Large/" + Name + L"." + Name));
        AresLog("[Classe] icone %d: %s", Tier, NameOf(Kept.Get()).c_str());
    }
    return (UTexture*)Kept.Get();
}

// Resultat affiche a l'ecran
static uint64 RankShownAt = 0;
static int RankGain = 0, RankMove = 0, RankFrom = 0;

static void RecordMatch(int Ours, int Theirs, int Kills, int Deaths, int Score, int Before, int After, int Move, const std::string& Map); // MenuPages.inl

static void ClientRankedUnsafe()
{
    static AShooterGameState* Known = nullptr;
    static bool bArmed = false; // vrai si on a vu la partie en cours : une partie compte une seule fois
    static uint64 SettleAt = 0;
    UWorld* World = UWorld::GetWorld();
    AShooterGameState* GameState = World && World->GameState ? World->GameState->Cast<AShooterGameState>() : nullptr;
    APlayerController* Local = GameState ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
    AShooterPlayerController* PC = Local ? Local->Cast<AShooterPlayerController>() : nullptr;
    UBombTeamComponent* Mine = PC ? GetPlayerTeam(PC) : nullptr;
    if (!GameState || !Mine || GameState->TeamComponents.Num() < 2)
        return;
    if (Known != GameState)
    {
        Known = GameState;
        bArmed = false;
        SettleAt = 0;
    }

    int Ours = 0, Theirs = 0;
    for (FAresTeamInfo& Info : GameState->TeamComponents)
    {
        UBombTeamComponent* Team = Info.Team ? Info.Team->Cast<UBombTeamComponent>() : nullptr;
        if (!Team)
            return;
        (Team->Team == Mine->Team ? Ours : Theirs) = Info.Wins;
    }
    if (max(Ours, Theirs) < kWinsNeeded)
    {
        bArmed = true;
        SettleAt = 0;
        return;
    }
    if (!bArmed)
        return;
    if (!SettleAt) // les dernieres eliminations arrivent parfois apres le score
        SettleAt = GetTickCount64() + 1500;
    if (GetTickCount64() < SettleAt)
        return;
    bArmed = false;

    AShooterPlayerState* State = PC->PlayerState ? PC->PlayerState->Cast<AShooterPlayerState>() : nullptr;
    const FTally Tally = State ? Tallies[State] : FTally();
    const bool bWon = Ours > Theirs;
    FRank& Rank = MyRank();
    RankFrom = Rank.RR;
    const int TierBefore = Rank.Tier;
    RankGain = RankChange(bWon, Ours, Theirs, Tally.Kills, Tally.Deaths);
    RankMove = ApplyRank(Rank, bWon, RankGain);
    SaveRank();
    const ECompetitiveMovement Move = RankMove > 0 ? ECompetitiveMovement::PROMOTED : RankMove < 0 ? ECompetitiveMovement::DEMOTED : bWon ? ECompetitiveMovement::INCREASE : ECompetitiveMovement::DECREASE;
    RecordMatch(Ours, Theirs, Tally.Kills, Tally.Deaths, Tally.Score, TierBefore, Rank.Tier, (int)Move, World->GetName());
    RankIcon(Rank.Tier); // chargee ici plutot que pendant le dessin
    RankShownAt = GetTickCount64();
    AresLog("[Classe] partie %s %d-%d, eliminations=%d morts=%d: %+d RR -> niveau=%d RR=%d (%s)", bWon ? "gagnee" : "perdue", Ours, Theirs, Tally.Kills, Tally.Deaths, RankGain, Rank.Tier, Rank.RR,
        RankMove > 0 ? "promotion" : RankMove < 0 ? "retrogradation" : "meme rang");
}

static void ClientRanked()
{
    static bool bBroken = false;
    if (bBroken || RunGuarded(ClientRankedUnsafe))
        return;
    bBroken = true;
    AresLog("[Classe] ERREUR : classement coupe");
}

static void DrawRanked(AHUD* Hud, UFont* Font)
{
    const uint64 Age = GetTickCount64() - RankShownAt;
    if (!RankShownAt || Age >= 9000)
        return;
    const FRank& Rank = MyRank();
    const float Fade = Age < 300 ? Age / 300.f : Age > 8500 ? (9000 - Age) / 500.f : 1.f;
    const float Unit = Hud->Canvas->SizeY / 1080.f, Middle = Hud->Canvas->SizeX * 0.5f;
    const float Wide = 560.f * Unit, Top = 510.f * Unit;
    FLinearColor Back{}, White{}, Tint{}, Dark{};
    Back.A = 0.7f * Fade;
    White.R = White.G = White.B = White.A = Fade;
    White.R = White.G = White.B = 1.f;
    Tint.R = RankGain > 0 ? 0.1f : 1.f;
    Tint.G = RankGain > 0 ? 0.85f : 0.2f;
    Tint.B = RankGain > 0 ? 0.65f : 0.25f;
    Tint.A = Fade;
    Dark.R = Dark.G = Dark.B = 0.25f;
    Dark.A = 0.8f * Fade;

    Hud->DrawRect(Back, Middle - Wide * 0.5f, Top, Wide, 330.f * Unit);
    Hud->DrawRect(Tint, Middle - Wide * 0.5f, Top, Wide, 4.f * Unit);
    if (UTexture* Icon = RankIcon(Rank.Tier))
        Hud->DrawTexture(Icon, Middle - 64.f * Unit, Top + 16.f * Unit, 128.f * Unit, 128.f * Unit, 0.f, 0.f, 1.f, 1.f, White, EBlendMode::BLEND_Translucent, 1.f, false, 0.f, FVector2D{});
    if (RankMove)
        DrawCentered(Hud, RankMove > 0 ? L"PROMOTION" : L"R\u00C9TROGRADATION", Font, Top + 148.f * Unit, 26.f * Unit, Tint);
    DrawCentered(Hud, RankName(Rank.Tier).c_str(), Font, Top + 178.f * Unit, 42.f * Unit, White);

    // La barre part de l'ancien total. Apres un changement de rang, elle part du bord.
    const float Slide = Age < 500 ? 0.f : Age > 2000 ? 1.f : (Age - 500) / 1500.f;
    const float From = RankMove > 0 ? 0.f : RankMove < 0 ? 100.f : (float)RankFrom;
    const float Shown = From + (Rank.RR - From) * Slide;
    const float Bar = 420.f * Unit, Full = min(Shown / 100.f, 1.f);
    Hud->DrawRect(Dark, Middle - Bar * 0.5f, Top + 236.f * Unit, Bar, 12.f * Unit);
    if (Full > 0.f)
        Hud->DrawRect(Tint, Middle - Bar * 0.5f, Top + 236.f * Unit, Bar * Full, 12.f * Unit);
    const std::wstring Line = (RankGain > 0 ? L"+" : L"") + std::to_wstring(RankGain) + L" RR      " + std::to_wstring((int)(Shown + 0.5f)) + (Rank.Tier < kLastTier ? L" / 100" : L" RR");
    DrawCentered(Hud, Line.c_str(), Font, Top + 262.f * Unit, 32.f * Unit, Tint);
}

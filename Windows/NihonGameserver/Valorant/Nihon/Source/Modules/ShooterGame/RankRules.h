#pragma once
// Regles du classement local. Aucun appel au jeu ici : ce fichier se teste tout seul.
//
// Numeros de rang du jeu : 0 = non classe, 3 = Fer 1 ... 23 = Immortel 3, 24 = Radiant.
#include <string>
#include <sstream>

static const int kFirstTier = 3, kLastTier = 24;

struct FRank
{
    int Tier = kFirstTier;
    int RR = 0;
    int Wins = 0;
    int Losses = 0;
};

inline int RankLimit(int Value, int Low, int High)
{
    return Value < Low ? Low : Value > High ? High : Value;
}

// Gain (positif) ou perte (negatif) : toujours de 10 a 30 points. L'ecart de manches compte
// le plus, puis les eliminations moins les morts.
inline int RankChange(bool bWon, int Ours, int Theirs, int Kills, int Deaths)
{
    const int Gap = Ours > Theirs ? Ours - Theirs : Theirs - Ours;
    const int Form = RankLimit((Kills - Deaths) / 3, -4, 4);
    return bWon ? RankLimit(14 + Gap + Form, 10, 30) : -RankLimit(10 + Gap - Form, 10, 30);
}

// Rend 1 = promotion, -1 = retrogradation, 0 = meme rang.
inline int ApplyRank(FRank& Rank, bool bWon, int Change)
{
    ++(bWon ? Rank.Wins : Rank.Losses);
    const int Before = Rank.RR;
    Rank.RR += Change;
    if (Rank.RR >= 100 && Rank.Tier < kLastTier)
    {
        ++Rank.Tier;
        Rank.RR = Rank.RR - 100 < 10 ? 10 : Rank.RR - 100;
        return 1;
    }
    if (Rank.RR < 0)
    {
        // Il faut deja etre a 0 pour descendre, comme dans le vrai jeu.
        if (Before > 0 || Rank.Tier == kFirstTier)
        {
            Rank.RR = 0;
            return 0;
        }
        --Rank.Tier;
        Rank.RR = Rank.RR + 100 < 70 ? 70 : Rank.RR + 100;
        return -1;
    }
    return 0;
}

inline std::wstring RankName(int Tier)
{
    static const wchar_t* Names[] = { L"FER", L"BRONZE", L"ARGENT", L"OR", L"PLATINE", L"DIAMANT", L"IMMORTEL" };
    if (Tier < kFirstTier || Tier > kLastTier)
        return L"NON CLASS\u00C9";
    if (Tier == kLastTier)
        return L"RADIANT";
    return std::wstring(Names[(Tier - kFirstTier) / 3]) + L" " + std::to_wstring((Tier - kFirstTier) % 3 + 1);
}

// Une ligne : rang, RR, victoires, defaites. Un fichier abime ou hors limites est refuse.
inline std::string WriteRank(const FRank& Rank)
{
    std::ostringstream Out;
    Out << Rank.Tier << ' ' << Rank.RR << ' ' << Rank.Wins << ' ' << Rank.Losses;
    return Out.str();
}

inline bool ReadRank(const std::string& Text, FRank& Rank)
{
    FRank Read;
    std::istringstream In(Text);
    if (!(In >> Read.Tier >> Read.RR >> Read.Wins >> Read.Losses))
        return false;
    if (Read.Tier < kFirstTier || Read.Tier > kLastTier || Read.RR < 0 || (Read.RR > 99 && Read.Tier < kLastTier) || Read.Wins < 0 || Read.Losses < 0)
        return false;
    Rank = Read;
    return true;
}

#include <pch.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <vector>
#include "LobbyLink.h"
#pragma comment(lib, "ws2_32.lib")

void AresLog(const char* Format, ...); // Launch.cpp
std::wstring ServerAddress();          // Launch.cpp

// Choix de l'agent a plusieurs. A ce moment-la les jeux ne sont pas encore connectes a la
// partie : chacun envoie son choix au serveur (UDP 7778) et recoit celui des autres.
// Rien d'autre ne circule : un numero tire au hasard, l'agent et le verrouillage.
static const uint16 kLobbyPort = 7778;
static const uint32 kHello = 0x4C535241, kList = 0x52535241;
static const int kMaxMates = 4;

#pragma pack(push, 1)
struct FLinkEntry { uint32 ID; int8 Agent; uint8 bLocked; uint8 Tier; uint8 Pad; }; // Tier : ancien octet vide, compatible avec les anciennes DLL
struct FLinkHello { uint32 Magic; FLinkEntry Me; };
struct FLinkList { uint32 Magic; uint32 Count; FLinkEntry Mates[kMaxMates]; };
#pragma pack(pop)

static SOCKET OpenLink(uint16 Port) // sans attente ; 0 = port au choix de Windows
{
    WSADATA Data;
    if (WSAStartup(MAKEWORD(2, 2), &Data) != 0)
        return INVALID_SOCKET;
    const SOCKET Link = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (Link == INVALID_SOCKET)
        return Link;
    u_long bNoWait = 1;
    sockaddr_in Local{};
    Local.sin_family = AF_INET;
    Local.sin_port = htons(Port);
    if (ioctlsocket(Link, FIONBIO, &bNoWait) != 0 || bind(Link, (sockaddr*)&Local, sizeof(Local)) != 0)
    {
        closesocket(Link);
        return INVALID_SOCKET;
    }
    return Link;
}

// --- Serveur ------------------------------------------------------------------
void HostLobby(const std::vector<int>& InGame)
{
    struct FGuest { FLinkEntry Entry; uint32 Address; uint64 SeenAt; };
    static std::vector<FGuest> Guests;
    static SOCKET Link = INVALID_SOCKET;
    static bool bOpened = false;
    if (!bOpened)
    {
        bOpened = true;
        Link = OpenLink(kLobbyPort);
        AresLog("[Lobby] choix a plusieurs, port %d: %s", (int)kLobbyPort, Link != INVALID_SOCKET ? "ok" : "ECHEC");
    }
    if (Link == INVALID_SOCKET)
        return;

    const uint64 Now = GetTickCount64();
    for (int i = 0; i < 32; i++)
    {
        FLinkHello Hello{};
        sockaddr_in From{};
        int Size = sizeof(From);
        const int Got = recvfrom(Link, (char*)&Hello, sizeof(Hello), 0, (sockaddr*)&From, &Size);
        if (Got < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
            break;
        if (Got != sizeof(Hello) || Hello.Magic != kHello || !Hello.Me.ID)
            continue;

        FGuest* Mine = nullptr;
        for (size_t n = 0; n < Guests.size();)
        {
            FGuest& Guest = Guests[n];
            const bool bIn = std::find(InGame.begin(), InGame.end(), (int)Guest.Entry.Agent) != InGame.end();
            if (Guest.Entry.bLocked && bIn) // il joue : sa fiche reste
                Guest.SeenAt = max(Guest.SeenAt, Now - 1000);
            const bool bOld = Guest.Entry.ID != Hello.Me.ID && Guest.Address == From.sin_addr.s_addr && Now - Guest.SeenAt > 3000; // jeu relance
            if (bOld || Now - Guest.SeenAt > (Guest.Entry.bLocked ? 60000u : 5000u))
                Guests.erase(Guests.begin() + n);
            else
                ++n;
        }
        for (FGuest& Guest : Guests)
            if (Guest.Entry.ID == Hello.Me.ID)
                Mine = &Guest;
        if (!Mine)
        {
            if (Guests.size() >= 10)
                continue;
            Guests.push_back({ Hello.Me, From.sin_addr.s_addr, Now });
            Mine = &Guests.back();
            AresLog("[Lobby] un joueur choisit son agent (%d sur l'ecran)", (int)Guests.size());
        }
        Mine->Entry = Hello.Me;
        Mine->SeenAt = Now;

        FLinkList List{};
        List.Magic = kList;
        for (const FGuest& Guest : Guests)
            if (Guest.Entry.ID != Hello.Me.ID && List.Count < kMaxMates)
                List.Mates[List.Count++] = Guest.Entry;
        for (int Agent : InGame) // deja en jeu et sans fiche
        {
            bool bKnown = false;
            for (uint32 n = 0; n < List.Count; n++)
                bKnown |= List.Mates[n].Agent == Agent && List.Mates[n].bLocked;
            if (!bKnown && List.Count < kMaxMates)
                List.Mates[List.Count++] = { 0xA0000000u + (uint32)Agent, (int8)Agent, 1, 0, 0 };
        }
        sendto(Link, (const char*)&List, sizeof(List), 0, (sockaddr*)&From, sizeof(From));
    }
}

// --- Client -------------------------------------------------------------------
void SyncLobby(int Agent, bool bLocked, int Tier, std::vector<FLobbyMate>& Mates)
{
    static SOCKET Link = INVALID_SOCKET;
    static sockaddr_in Server{};
    static bool bOpened = false;
    static uint32 ID = 0;
    static uint64 HeardAt = 0;
    if (!bOpened)
    {
        bOpened = true;
        Link = OpenLink(0);
        const std::wstring Full = ServerAddress();
        const std::wstring Wide = Full.substr(0, Full.find(L':'));
        const std::string Host(Wide.begin(), Wide.end());
        Server.sin_family = AF_INET;
        Server.sin_port = htons(kLobbyPort);
        addrinfo Wanted{}, *Found = nullptr;
        Wanted.ai_family = AF_INET;
        bool bKnown = inet_pton(AF_INET, Host.c_str(), &Server.sin_addr) == 1;
        if (!bKnown && Link != INVALID_SOCKET && getaddrinfo(Host.c_str(), nullptr, &Wanted, &Found) == 0 && Found)
        {
            Server.sin_addr = ((sockaddr_in*)Found->ai_addr)->sin_addr;
            freeaddrinfo(Found);
            bKnown = true;
        }
        if (!bKnown && Link != INVALID_SOCKET)
        {
            closesocket(Link);
            Link = INVALID_SOCKET;
        }
        LARGE_INTEGER Clock;
        QueryPerformanceCounter(&Clock);
        ID = ((uint32)Clock.QuadPart * 2654435761u ^ GetCurrentProcessId()) & 0x7FFFFFFF;
        ID = ID ? ID : 1;
        AresLog("[Lobby] choix a plusieurs avec %s: %s", Host.c_str(), Link != INVALID_SOCKET ? "ok" : "ECHEC");
    }
    if (Link == INVALID_SOCKET)
        return;

    FLinkHello Hello{ kHello, { ID, (int8)Agent, (uint8)bLocked, (uint8)Tier, 0 } };
    sendto(Link, (const char*)&Hello, sizeof(Hello), 0, (sockaddr*)&Server, sizeof(Server));

    const uint64 Now = GetTickCount64();
    for (int i = 0; i < 32; i++)
    {
        FLinkList List{};
        sockaddr_in From{};
        int Size = sizeof(From);
        const int Got = recvfrom(Link, (char*)&List, sizeof(List), 0, (sockaddr*)&From, &Size);
        if (Got < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
            break;
        if (Got != sizeof(List) || List.Magic != kList || List.Count > kMaxMates || From.sin_addr.s_addr != Server.sin_addr.s_addr)
            continue;
        if (!HeardAt)
            AresLog("[Lobby] le serveur repond, %u autre(s) joueur(s)", List.Count);
        HeardAt = Now;
        Mates.clear();
        for (uint32 n = 0; n < List.Count; n++)
            Mates.push_back({ List.Mates[n].ID, (int)List.Mates[n].Agent, List.Mates[n].bLocked != 0, List.Mates[n].Tier <= 24 ? (int)List.Mates[n].Tier : 0 });
    }
    if (Now - HeardAt > 5000)
        Mates.clear();
}

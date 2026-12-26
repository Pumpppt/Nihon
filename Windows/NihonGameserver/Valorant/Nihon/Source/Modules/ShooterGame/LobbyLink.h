#pragma once
#include <vector>

struct FLobbyMate
{
    uint32 ID;
    int Agent; // numero dans AgentNames, -1 = pas encore choisi
    bool bLocked;
    int Tier; // rang, 0 = inconnu
};

void HostLobby(const std::vector<int>& InGame);                            // serveur, une fois par image
void SyncLobby(int Agent, bool bLocked, int Tier, std::vector<FLobbyMate>& Mates);   // client, quatre fois par seconde

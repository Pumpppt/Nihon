#pragma once

#include <string>
#include <vector>

namespace NihonGS {

struct ArenaInfo {
    std::string DisplayName;
    std::string MapName;
};

struct PlaylistInfo {
    int PlaylistId = 0;
    std::string DisplayName;
    std::string Description;
    std::string GameClass;
    std::string ServerCommand;
    std::string DefaultMap;
    int PlayerCount = 4;
    bool IsRanked = false;
};

struct MutatorOption {
    std::string Label;
    std::string Tag;
};

struct MutatorCategory {
    std::string Name;
    std::vector<MutatorOption> Options;
    int SelectedIndex = 0;
};

struct ServerSettings {
    int ArenaIndex = 0;
    char CustomMap[128] = {};
    int PlaylistIndex = 0;
    int TeamSize = 2;
    int Port = 7777;
    int MaxConnections = 10;
    char Password[64] = {};
    float LiveSlomo = 1.0f;
    bool HeadlessHost = true;
    bool Ranked = false;
    bool StartWithOnePlayer = true;
    bool FillWithAI = true;
    int PreferredTeam = -1; // -1 = Auto, 0 = Blue, 1 = Orange
    char DefaultBotName[64] = {};
};

struct MatchPlayerInfo {
    uintptr_t PriPtr = 0;
    std::string Name;
    int TeamIndex = -1; // 0 = Blue, 1 = Orange, -1 = Unassigned/Spectator
    bool IsBot = false;
    int Score = 0;
    int Goals = 0;
};

struct MatchTeamsSnapshot {
    bool InMatch = false;
    bool MatchStarted = false;
    std::string StateName;
    std::string BlueName = "Blue";
    std::string OrangeName = "Orange";
    int BlueScore = 0;
    int OrangeScore = 0;
    std::vector<MatchPlayerInfo> Players;
};

struct DynamicCatalog {
    std::vector<ArenaInfo> Arenas;
    std::vector<PlaylistInfo> Playlists;
    std::vector<MutatorCategory> Mutators;
    bool Loaded = false;
};

}

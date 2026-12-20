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
};

struct DynamicCatalog {
    std::vector<ArenaInfo> Arenas;
    std::vector<PlaylistInfo> Playlists;
    std::vector<MutatorCategory> Mutators;
    bool Loaded = false;
};

}

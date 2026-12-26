#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace NihonGS {

struct MapEntry {
    std::string DisplayName;
    std::string MapPath;
    std::string CodeName;
};

struct GameModeEntry {
    std::string DisplayName;
    std::string Options;
    std::string Description;
    int DefaultMaxPlayers = 7;
};

struct GameCatalog {
    std::vector<MapEntry> Maps;
    std::vector<GameModeEntry> Modes;
    bool Populated = false;
};

struct ServerSettings {
    int MapIndex = 0;
    int ModeIndex = 0;
    int Port = 7777;
    int MaxPlayers = 7;
    bool ListenServer = true;
    bool AutoStartMap = false;
    bool ForceStartMatch = true;
    bool InfiniteMonsterAbilities = false;
    int PlayerJoinRole = 1; // 0 = Auto, 1 = Specialist, 2 = Monster
    int MonsterType = 0;    // 0 = Huggy Wuggy, 1 = Mommy Long Legs, 2 = Boxy Boo
    char CustomMap[160] = "";
    char ConnectAddress[64] = "127.0.0.1";
};

enum class ServerState {
    Initializing,
    Ready,
    Starting,
    Listening
};

struct PlayerEntry {
    uintptr_t PlayerStatePtr = 0;
    std::string Name;
    int PlayerId = 0;
    bool IsBot = false;
    bool IsMonster = false;
};

struct MatchSnapshot {
    bool InMatch = false;
    bool Listening = false;
    std::string CurrentMap;
    int ConnectionCount = 0;
    std::vector<PlayerEntry> Players;
};

} // namespace NihonGS

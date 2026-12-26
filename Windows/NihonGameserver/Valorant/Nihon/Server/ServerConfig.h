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
    std::string ModePath;
    std::string Description;
    int DefaultMaxPlayers = 10;
};

struct AgentEntry {
    std::string DisplayName;
    std::string CodeName;
    std::wstring BlueprintPath;
    std::string Role;
};

struct GameCatalog {
    std::vector<MapEntry> Maps;
    std::vector<GameModeEntry> Modes;
    std::vector<AgentEntry> Agents;
    bool Populated = false;
};

struct BotSlotConfig {
    char Name[32] = "Bot";
    int AgentIndex = 1; // 1 = Jett (0 is "In-Game Agent Select")
    bool CustomSpawn = false;
    float SpawnNormX = 0.5f;
    float SpawnNormY = 0.25f;
    bool CustomGoal = false;
    float GoalNormX = 0.5f;
    float GoalNormY = 0.75f;
};

struct ServerSettings {
    int MapIndex = 0;
    int ModeIndex = 0;
    int AgentIndex = 0;
    int Port = 7777;
    int MaxPlayers = 10;
    int BuyPhaseSeconds = 30;
    int RoundSeconds = 100;
    int RoundEndSeconds = 7;
    int StartingCredits = 9000;
    int BotCount = 3;
    int SelectedBotIndex = 0;
    BotSlotConfig Bots[5] = {
        { "Bot Alpha",   1, false, 0.35f, 0.22f, false, 0.30f, 0.72f },
        { "Bot Bravo",   2, false, 0.50f, 0.20f, false, 0.50f, 0.70f },
        { "Bot Charlie", 3, false, 0.65f, 0.22f, false, 0.70f, 0.72f },
        { "Bot Delta",   4, false, 0.42f, 0.28f, false, 0.35f, 0.65f },
        { "Bot Echo",    5, false, 0.58f, 0.28f, false, 0.65f, 0.65f }
    };
    bool StartInBuyPhase = true;
    bool AutoAdvancePhases = true;
    bool AutoStartMap = false;
    bool DedicatedServer = true;
    bool InfiniteCredits = false;
    bool InfiniteAbilities = false;
    char CustomMap[160] = "";
    char ConnectAddress[64] = "127.0.0.1";
};

enum class ServerState {
    Initializing,
    Ready,
    Starting,
    Listening
};

enum class MatchPhaseKind : int {
    Waiting = 0,
    BuyPhase = 1,
    InRound = 2,
    RoundEnding = 3
};

struct PlayerEntry {
    uintptr_t ControllerPtr = 0;
    std::string Name;
    std::string Agent;
    int TeamIndex = -1;
    bool IsAlive = true;
    bool HasPos = false;
    float NormX = 0.5f;
    float NormY = 0.5f;
};

struct BotLivePos {
    bool Active = false;
    bool Alive = false;
    float NormX = 0.5f;
    float NormY = 0.5f;
};

struct MinimapData {
    std::string MapCode;
    int Width = 0;
    int Height = 0;
    std::vector<uint8_t> PixelsRGBA;
    std::string PngPath;
    uint32_t Version = 0;
    bool HasTransform = false;
    float U0 = 0.f, dUx = 0.f, dUy = 0.f;
    float V0 = 0.f, dVx = 0.f, dVy = 0.f;
};

struct MatchSnapshot {
    bool InMatch = false;
    bool Listening = false;
    bool ShopOpen = false;
    int RoundNumber = 1;
    float PhaseTimeRemaining = 0.0f;
    MatchPhaseKind Phase = MatchPhaseKind::Waiting;
    std::string CurrentMap;
    std::string RoundPhase;
    int AttackerScore = 0;
    int DefenderScore = 0;
    int ConnectionCount = 0;
    BotLivePos LiveBots[5];
    std::vector<PlayerEntry> Players;
};

}

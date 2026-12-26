#pragma once

#include "ServerConfig.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string>
#include <unordered_set>
#include <vector>

namespace NihonGS {

enum class ServerState : int {
    Initializing = 0,
    Ready = 1,
    Listening = 2
};

class GameServer {
public:
    static void Start(HMODULE selfModule);
    static void Stop();

    static ServerSettings& Settings() { return s_Settings; }
    static DynamicCatalog& Catalog() { return s_Catalog; }
    static ServerState State() { return static_cast<ServerState>(s_State.load()); }
    static bool IsEngineReady() { return s_EngineReady.load(); }

    static std::string BuildLaunchURL(const ServerSettings& cfg);
    static void StartMatch();
    static void RestartMatch();
    static void ForceStartMatch();
    static void ReturnToMenu();
    static void QueueCommand(const std::wstring& cmd);
    static void QueueCommandUtf8(const std::string& cmd);

    // Teams, goals, and bot renaming (thread-safe, executed on GameThread)
    static MatchTeamsSnapshot GetTeamsSnapshot();
    static void SetPlayerTeam(uintptr_t priPtr, int teamIndex);
    static void AddTeamGoal(int teamIndex, int delta);
    static void RenameBot(uintptr_t priPtr, const std::string& newName);
    static void RenameAllBots(const std::string& baseName);

    static std::string LastLaunchedURL();

private:
    enum class PendingActionType {
        StartMatch,
        ReturnToMenu,
        ForceStart,
        SetPlayerTeam,
        AddTeamGoal,
        RenameBot,
        RenameAllBots
    };

    struct PendingAction {
        PendingActionType Type;
        uintptr_t TargetPtr = 0;
        int IntArg = 0;
        int IntArg2 = 0;
        std::string StrArg;
    };

    static DWORD WINAPI WorkerThread(LPVOID param);
    static void DiscoverCatalog();
    static bool InstallViewportHook(void* viewportObj);
    static void RemoveViewportHook();
    static void InstallGameEventHook(void* gameEventObj);
    static void InstallMatchTypeHook(void* matchTypeObj);
    static void HookedProcessEvent(void* obj, void* func, void* parms, void* result);
    static void HookedGameEventPE(void* obj, void* func, void* parms, void* result);
    static void HookedMatchTypePE(void* obj, void* func, void* parms, void* result);
    static void ExecuteOnGameThread(void* viewportObj, const std::wstring& cmd);
    static void DestroyLocalPlayerOnGameThread(void* viewportObj);
    static void ProcessPendingActionsOnGameThread(void* viewportObj);
    static void ConfigureMatchOnGameThread();
    static void UpdateTeamsSnapshotOnGameThread(void* gameEventObj);
    static bool ApplyMatchTypeOnGameThread(void* origPEPtr, void* gameEventObj);

    static inline HMODULE s_SelfModule = nullptr;
    static inline HANDLE s_Thread = nullptr;
    static inline std::atomic<bool> s_Running{ false };
    static inline std::atomic<bool> s_EngineReady{ false };
    static inline std::atomic<int> s_State{ 0 };
    static inline std::atomic<bool> s_InHook{ false };
    static inline std::atomic<bool> s_PendingStripLocalPlayer{ false };

    static inline void** s_HookedSlot = nullptr;
    static inline void* s_OriginalProcessEvent = nullptr;
    static inline void** s_GameEventHookedSlot = nullptr;
    static inline void* s_GameEventOrigPE = nullptr;
    static inline void** s_MatchTypeHookedSlot = nullptr;
    static inline void* s_MatchTypeOrigPE = nullptr;
    static inline void* s_FnViewportConsoleCommand = nullptr;
    static inline void* s_GamePlayersArray = nullptr;
    static inline int32_t s_SavedGamePlayersCount = 0;

    // Game-thread-only match lifecycle state
    static inline void* s_ConfiguredGameEvent = nullptr;
    static inline void* s_PreviousGameEvent = nullptr;
    static inline void* s_ConfiguredGRI = nullptr;
    static inline void* s_PreviousGRI = nullptr;
    static inline bool s_AwaitingNewMatch = false;
    static inline uint64_t s_MatchStartRequestMs = 0;
    static inline bool s_GriConfigured = false;
    static inline bool s_HostPlayerRemoved = false;
    static inline bool s_MatchAutoStarted = false;
    static inline int32_t s_PlayersArrayOff = -1;
    static inline uint64_t s_FirstPlayerJoinMs = 0;
    static inline uint64_t s_LastScanMs = 0;
    static inline uint64_t s_LastSnapshotMs = 0;
    static inline std::unordered_set<uintptr_t> s_AutoAssignedPRIs;
    static inline std::unordered_set<uintptr_t> s_AutoRenamedBotPRIs;

    static inline ServerSettings s_Settings{};
    static inline DynamicCatalog s_Catalog{};
    static inline std::mutex s_CmdMutex;
    static inline std::queue<std::wstring> s_PendingCommands;
    static inline std::queue<PendingAction> s_PendingActions;
    static inline std::string s_LastURL;

    static inline std::mutex s_SnapshotMutex;
    static inline MatchTeamsSnapshot s_TeamsSnapshot{};
};

}

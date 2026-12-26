#pragma once

#include "ServerConfig.h"
#include <Windows.h>
#include <string>

namespace NihonGS {

class GameServer {
public:
    static bool Init(HMODULE selfModule);
    static void Shutdown();

    static ServerSettings& Settings();
    static GameCatalog& Catalog();
    static ServerState State();
    static bool IsSdkReady();
    static bool IsClientRole();

    static void StartMatch();
    static void RestartMatch();
    static void ReturnToMenu();
    static void ForceStartMatchNow();
    static void SetAllPlayersRole(bool asMonster);
    static void SetPlayerRole(uintptr_t playerStatePtr, bool asMonster);
    static void QueueCommandUtf8(const std::string& cmd);

    static MatchSnapshot GetSnapshot();

    static int GetObjectCount();
    static int DumpObjects(const std::string& filePath);
    static int DumpClasses(const std::string& filePath);
    static int DumpFunctions(const std::string& filePath);
};

} // namespace NihonGS

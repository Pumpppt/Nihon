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
    static void QueueCommandUtf8(const std::string& cmd);

    static void TriggerBuyPhase();
    static void TriggerInRound();
    static void TriggerNextRound();
    static void ToggleShop();
    static void GiveMaxCreditsAndAbilities();

    static MatchSnapshot GetSnapshot();
    static void RequestMinimap(const std::string& mapCode, const std::string& mapPath);
    static bool GetMinimapData(MinimapData& outData);
    static void SyncBotNamesToBackend();

    static int GetObjectCount();
    static int DumpObjects(const std::string& filePath);
    static int DumpClasses(const std::string& filePath);
    static int DumpFunctions(const std::string& filePath);
};

}

#include <Windows.h>
#include "Core/Logger.h"
#include "Server/GameServer.h"
#include "GUI/NihonGUI.h"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        NihonGS::Logger::Init(hModule);
        NihonGS::GameServer::Start(hModule);
        NihonGS::NihonGUI::Start(hModule);
        break;
    case DLL_PROCESS_DETACH:
        NihonGS::NihonGUI::Stop();
        NihonGS::GameServer::Stop();
        NihonGS::Logger::Shutdown();
        break;
    default:
        break;
    }
    return TRUE;
}

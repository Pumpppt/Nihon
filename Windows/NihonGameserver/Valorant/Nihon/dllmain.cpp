#include <Windows.h>
#include "Core/Logger.h"
#include "Server/GameServer.h"
#include "GUI/NihonGUI.h"

namespace {

HANDLE g_WorkerThread = nullptr;

DWORD WINAPI BootstrapThread(LPVOID param) {
    HMODULE selfModule = static_cast<HMODULE>(param);

    NihonGS::Logger::Init(selfModule, true);
    NihonGS::Logger::Info("Nihon Valorant Gameserver loaded (release-01.08-shipping-10-471230)");

    if (!NihonGS::GameServer::IsClientRole()) {
        NihonGS::NihonGUI::Start(selfModule);
    }

    NihonGS::GameServer::Init(selfModule);
    return 0;
}

}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        g_WorkerThread = CreateThread(nullptr, 0, &BootstrapThread, hModule, 0, nullptr);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        NihonGS::NihonGUI::Stop();
        NihonGS::GameServer::Shutdown();
        NihonGS::Logger::Shutdown();
        if (g_WorkerThread) {
            CloseHandle(g_WorkerThread);
            g_WorkerThread = nullptr;
        }
    }
    return TRUE;
}

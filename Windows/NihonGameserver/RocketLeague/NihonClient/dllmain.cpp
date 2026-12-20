#include <Windows.h>
#include "Core/Logger.h"
#include "Console/ConsoleUnlocker.h"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        NihonConsole::Logger::Init(hModule);
        NihonConsole::ConsoleUnlocker::Start(hModule);
        break;
    case DLL_PROCESS_DETACH:
        NihonConsole::ConsoleUnlocker::Stop();
        NihonConsole::Logger::Shutdown();
        break;
    default:
        break;
    }
    return TRUE;
}

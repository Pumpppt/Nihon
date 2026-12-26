#include <Windows.h>
#include "Core/Logger.h"
#include "Console/ConsoleUnlocker.h"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        NihonConsole::Logger::Init(hModule, false, true);
        NihonConsole::Logger::Info("NihonClient (Project Playtime Console Unlocker) loaded");
        NihonConsole::ConsoleUnlocker::Start(hModule);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        NihonConsole::ConsoleUnlocker::Stop();
        NihonConsole::Logger::Shutdown();
    }
    return TRUE;
}

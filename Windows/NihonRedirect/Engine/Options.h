#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace Nihon
{
    enum class RedirectType
    {
        Fortnite,
        UEFN,
        RocketLeague,
        Valorant,
        ProjectPlaytime
    };

    enum class RedirectMode
    {
        Default,
        Hybrid,
        Dev,
        All,
        Dumper
    };

    namespace Options
    {
        inline bool Console = false;
        inline bool ManualMapping = false;
        inline RedirectType RedType = RedirectType::Fortnite;

        inline std::wstring BackendUrl = L"http://127.0.0.1:5595";
        inline std::wstring BackendHost = L"127.0.0.1";
        inline int BackendPort = 5595;
        inline bool BackendUseExternal = false;

        inline bool FixMemLeakFortnite = true;
        inline bool FixMemLeakUefn = true;

        inline bool UefnOpenFrontend = true;
        inline std::wstring UefnFrontendMap = L"Frontend";
        inline int UefnOpenDelayMs = 3000;

        inline std::wstring ProjectPlaytimeSteamAppId = L"1961460";
        inline bool ProjectPlaytimeAutoLoadSteam = true;

        inline RedirectMode Mode = RedirectMode::Default;
        inline std::vector<std::wstring> RedirectHosts;
        inline std::vector<std::wstring> RedirectPaths;
        inline std::vector<std::wstring> RedirectPathsDev;

        inline bool CrashReporter = true;
        inline bool LogFile = true;
        inline bool GameserverEnabled = true;

        std::wstring Directory();

        void Load();
    }
}

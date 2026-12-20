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
        RocketLeague
    };

    // Which requests leave for the backend. Mirrors the reference lib's URL sets.
    enum class RedirectMode
    {
        Default, // every request to a host in redirectHosts (private server)
        Hybrid,  // only requests whose path starts with one of redirectPaths, everything else stays official
        Dev,     // like hybrid but only the redirectPathsDev subset (profile / affiliates / content pages)
        All,     // every request
        Dumper   // no redirection; dumps client requests and server responses to dumps/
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

        // UEFN: open the Frontend level once the redirect is active (uefn.openFrontend in config.json)
        inline bool UefnOpenFrontend = true;
        inline std::wstring UefnFrontendMap = L"Frontend";
        inline int UefnOpenDelayMs = 3000;


        inline RedirectMode Mode = RedirectMode::Default;
        inline std::vector<std::wstring> RedirectHosts;
        inline std::vector<std::wstring> RedirectPaths;
        inline std::vector<std::wstring> RedirectPathsDev;

        inline bool CrashReporter = true;
        inline bool LogFile = true;

        // Folder this dll lives in, with trailing slash. config.json and the log files sit there.
        std::wstring Directory();

        void Load();
    }
}

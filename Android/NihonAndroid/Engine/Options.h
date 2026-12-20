#pragma once
#include <string>
#include <vector>

namespace Nihon
{
    enum class RedirectMode
    {
        Default, // every request to a host in redirectHosts
        Hybrid,  // only requests whose path starts with one of redirectPaths
        Dev,     // like hybrid but only redirectPathsDev subset
        All      // every request
    };

    namespace Options
    {
        // ---- Compile-time defaults (also overridable at runtime via config.json or UE command line) ----
        inline bool Console = true; // Android logcat info logs
        inline bool LogFile = true; // Write NihonRedirect.log in app files dir
        inline bool CrashReporter = true;

        inline std::string BackendUrl = "http://192.168.1.99:8080";
        inline std::string BackendHost = "192.168.1.99";
        inline int BackendPort = 8080;
        inline bool BackendUseExternal = true; // On Android, normally points to an external server

        inline bool BypassSsl = false;           // Disables curl SSL peer/host verification (for Fiddler/mitm debugging)
        inline bool UseProcessRequest = true;    // CurlFallback first -> upgrade to ProcessRequest & undo curl hooks
        inline bool UseEos = true;               // Hook libEOSSDK.so / libEOSSDK-Android-Shipping.so when loaded
        inline bool FixMemLeakFortnite = true;

        // Partyhub JNI URLs (Moonwave compatibility)
        inline std::string LoginUrl = "http://192.168.1.99:8080/login";
        inline std::string RegisterUrl = "http://192.168.1.99:8080/register";

        inline RedirectMode Mode = RedirectMode::Default;
        inline std::vector<std::string> RedirectHosts;
        inline std::vector<std::string> RedirectPaths;
        inline std::vector<std::string> RedirectPathsDev;

        // Writable app directory for logs/configs (with trailing '/'), and directory containing libnihon.so.
        std::string Directory();
        std::string ModuleDirectory();
        const std::string& PackageName();

        void Load();
    }
}

#include "Options.h"
#include "Logger.h"
#include <fstream>
#include <sstream>
#include <cwctype>
#include <cstdlib>

namespace Nihon
{
    namespace Options
    {
        namespace
        {
            std::wstring ModuleDirectory()
            {
                wchar_t path[MAX_PATH]{};
                HMODULE self = nullptr;
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    (LPCWSTR)&ModuleDirectory, &self);
                DWORD length = GetModuleFileNameW(self, path, MAX_PATH);
                if (length == 0 || length >= MAX_PATH)
                    return L"";
                std::wstring full(path, length);
                size_t slash = full.find_last_of(L"\\/");
                return slash == std::wstring::npos ? L"" : full.substr(0, slash + 1);
            }

            std::string ReadFileUtf8(const std::wstring& path)
            {
                std::ifstream file(path, std::ios::binary);
                if (!file)
                    return "";
                std::ostringstream buffer;
                buffer << file.rdbuf();
                return buffer.str();
            }

            std::wstring Widen(const std::string& narrow)
            {
                if (narrow.empty())
                    return L"";
                int needed = MultiByteToWideChar(CP_UTF8, 0, narrow.c_str(), (int)narrow.size(), nullptr, 0);
                std::wstring wide(needed, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, narrow.c_str(), (int)narrow.size(), wide.data(), needed);
                return wide;
            }

            size_t SkipWhitespace(const std::string& json, size_t pos)
            {
                while (pos < json.size() && (unsigned char)json[pos] <= ' ')
                    pos++;
                return pos;
            }

            bool FindKey(const std::string& json, const std::string& key, size_t& valueStart)
            {
                std::string pattern = "\"" + key + "\"";
                size_t pos = json.find(pattern);
                if (pos == std::string::npos)
                    return false;
                pos += pattern.size();
                pos = SkipWhitespace(json, pos);
                if (pos >= json.size() || json[pos] != ':')
                    return false;
                pos++;
                valueStart = SkipWhitespace(json, pos);
                return true;
            }

            bool GetString(const std::string& json, const std::string& key, std::string& out)
            {
                size_t pos;
                if (!FindKey(json, key, pos) || pos >= json.size() || json[pos] != '"')
                    return false;
                pos++;
                size_t end = json.find('"', pos);
                if (end == std::string::npos)
                    return false;
                out = json.substr(pos, end - pos);
                return true;
            }

            bool GetBool(const std::string& json, const std::string& key, bool& out)
            {
                size_t pos;
                if (!FindKey(json, key, pos))
                    return false;
                if (json.compare(pos, 4, "true") == 0)
                {
                    out = true;
                    return true;
                }
                if (json.compare(pos, 5, "false") == 0)
                {
                    out = false;
                    return true;
                }
                return false;
            }

            bool GetObjectSlice(const std::string& json, const std::string& key, std::string& out)
            {
                size_t pos;
                if (!FindKey(json, key, pos) || pos >= json.size() || json[pos] != '{')
                    return false;

                int depth = 0;
                size_t start = pos;
                size_t cursor = pos;
                for (; cursor < json.size(); cursor++)
                {
                    if (json[cursor] == '{')
                        depth++;
                    else if (json[cursor] == '}')
                    {
                        depth--;
                        if (depth == 0)
                        {
                            cursor++;
                            break;
                        }
                    }
                }

                out = json.substr(start, cursor - start);
                return true;
            }

            bool GetArray(const std::string& json, const std::string& key, std::vector<std::wstring>& out)
            {
                size_t pos;
                if (!FindKey(json, key, pos) || pos >= json.size() || json[pos] != '[')
                    return false;
                size_t end = json.find(']', pos);
                if (end == std::string::npos)
                    return false;

                out.clear();
                size_t cursor = pos + 1;
                while (cursor < end)
                {
                    size_t quoteStart = json.find('"', cursor);
                    if (quoteStart == std::string::npos || quoteStart > end)
                        break;
                    size_t quoteEnd = json.find('"', quoteStart + 1);
                    if (quoteEnd == std::string::npos || quoteEnd > end)
                        break;
                    out.push_back(Widen(json.substr(quoteStart + 1, quoteEnd - quoteStart - 1)));
                    cursor = quoteEnd + 1;
                }
                return true;
            }

            void SplitBackend(const std::wstring& url)
            {
                size_t schemeEnd = url.find(L"://");
                size_t hostStart = schemeEnd == std::wstring::npos ? 0 : schemeEnd + 3;
                size_t pathStart = url.find(L'/', hostStart);
                std::wstring authority = url.substr(hostStart, pathStart == std::wstring::npos ? std::wstring::npos : pathStart - hostStart);

                size_t portSep = authority.find(L':');
                if (portSep == std::wstring::npos)
                {
                    BackendHost = authority;
                    return;
                }

                BackendHost = authority.substr(0, portSep);
                try
                {
                    BackendPort = std::stoi(authority.substr(portSep + 1));
                }
                catch (...)
                {
                    BackendPort = 5595;
                }
            }

            std::vector<std::wstring> DefaultRedirectHosts()
            {
                return {
                    L"ol.epicgames.com", L"ol.epicgames.net", L"on.epicgames.com",
                    L"game-social.epicgames.com", L"ak.epicgames.com",
                    L"epicgames.dev", L"superawesome.com"
                };
            }

            std::vector<std::wstring> DefaultRedirectPaths()
            {
                return {
                    L"/fortnite/api/v2/versioncheck/", L"/fortnite/api/game/v2/profile/",
                    L"/content/api/pages/", L"/affiliate/api/public/affiliates/slug",
                    L"/socialban/api/public/v1", L"/fortnite/api/cloudstorage/system"
                };
            }

            std::vector<std::wstring> DefaultRedirectPathsDev()
            {
                return {
                    L"/fortnite/api/game/v2/profile/", L"/affiliate/api/public/affiliates/slug",
                    L"/content/api/pages/"
                };
            }

            std::vector<std::wstring> DefaultRocketRedirectHosts()
            {
                return {
                    L"psynet.gg", L"rl-psy.net", L"psyonix.com",
                    L"rocketleague.com", L"rl-cdn.com",
                    L"epicgames.dev", L"epicgames.com"
                };
            }

            std::vector<std::wstring> DefaultRocketRedirectPaths()
            {
                return {
                    L"/v2/Config/", L"/Services", L"/rpc", L"/ws",
                    L"/Auth/", L"/api/"
                };
            }

            std::vector<std::wstring> DefaultRocketRedirectPathsDev()
            {
                return {
                    L"/Services", L"/rpc", L"/Auth/"
                };
            }

            std::vector<std::wstring> DefaultValorantRedirectHosts()
            {
                return {
                    L"pvp.net", L"riotgames.com", L"riotcdn.net",
                    L"rgpub.io", L"valorant.com"
                };
            }

            std::vector<std::wstring> DefaultValorantRedirectPaths()
            {
                return {
                    L"/v1/", L"/v2/", L"/v3/", L"/session/", L"/entitlements/",
                    L"/store/", L"/mmr/", L"/match-details/", L"/core-game/",
                    L"/pregame/", L"/parties/", L"/contracts/", L"/personalization/",
                    L"/name-service/", L"/account-xp/", L"/config/"
                };
            }

            std::vector<std::wstring> DefaultValorantRedirectPathsDev()
            {
                return {
                    L"/entitlements/", L"/store/", L"/contracts/", L"/personalization/"
                };
            }

            std::vector<std::wstring> DefaultProjectPlaytimeRedirectHosts()
            {
                return {
                    L"emob.dev", L"api.emob.dev",
                    L"epicgames.dev", L"epicgames.com",
                    L"playfabapi.com", L"steampowered.com",
                    L"mobentertainment.com", L"mobgames.com"
                };
            }

            std::vector<std::wstring> DefaultProjectPlaytimeRedirectPaths()
            {
                return {
                    L"/users/", L"/users", L"/shoppy", L"/toy-boxes/", L"/health",
                    L"/auth/", L"/epic/", L"/sdk/", L"/matchmaking/",
                    L"/lobby/", L"/ecom/", L"/friends/", L"/presence/",
                    L"/telemetry/", L"/Client/", L"/api/"
                };
            }

            std::vector<std::wstring> DefaultProjectPlaytimeRedirectPathsDev()
            {
                return {
                    L"/users/", L"/shoppy", L"/toy-boxes/", L"/health",
                    L"/auth/", L"/epic/", L"/sdk/", L"/Client/"
                };
            }

            RedirectType ParseRedType(const std::wstring& value)
            {
                if (_wcsicmp(value.c_str(), L"uefn") == 0)
                    return RedirectType::UEFN;
                if (_wcsicmp(value.c_str(), L"rocketleague") == 0 ||
                    _wcsicmp(value.c_str(), L"rocketgame") == 0 ||
                    _wcsicmp(value.c_str(), L"rocket") == 0 ||
                    _wcsicmp(value.c_str(), L"rl") == 0)
                    return RedirectType::RocketLeague;
                if (_wcsicmp(value.c_str(), L"valorant") == 0 ||
                    _wcsicmp(value.c_str(), L"shootergame") == 0 ||
                    _wcsicmp(value.c_str(), L"shooter") == 0 ||
                    _wcsicmp(value.c_str(), L"val") == 0)
                    return RedirectType::Valorant;
                if (_wcsicmp(value.c_str(), L"projectplaytime") == 0 ||
                    _wcsicmp(value.c_str(), L"playtime") == 0 ||
                    _wcsicmp(value.c_str(), L"playtime_multiplayer") == 0 ||
                    _wcsicmp(value.c_str(), L"ppt") == 0)
                    return RedirectType::ProjectPlaytime;
                return RedirectType::Fortnite;
            }

            const char* RedTypeName(RedirectType type)
            {
                switch (type)
                {
                case RedirectType::UEFN: return "uefn";
                case RedirectType::RocketLeague: return "rocketleague";
                case RedirectType::Valorant: return "valorant";
                case RedirectType::ProjectPlaytime: return "projectplaytime";
                default: return "fortnite";
                }
            }

            RedirectMode ParseMode(const std::wstring& value)
            {
                if (_wcsicmp(value.c_str(), L"hybrid") == 0)
                    return RedirectMode::Hybrid;
                if (_wcsicmp(value.c_str(), L"dev") == 0)
                    return RedirectMode::Dev;
                if (_wcsicmp(value.c_str(), L"all") == 0)
                    return RedirectMode::All;
                if (_wcsicmp(value.c_str(), L"dumper") == 0 || _wcsicmp(value.c_str(), L"dump") == 0)
                    return RedirectMode::Dumper;
                return RedirectMode::Default;
            }

            const char* ModeName(RedirectMode mode)
            {
                switch (mode)
                {
                case RedirectMode::Hybrid: return "hybrid";
                case RedirectMode::Dev: return "dev";
                case RedirectMode::All: return "all";
                case RedirectMode::Dumper: return "dumper";
                default: return "default";
                }
            }

            std::vector<std::wstring> TokenizeCommandLine(const std::wstring& cmd)
            {
                std::vector<std::wstring> tokens;
                size_t i = 0, n = cmd.size();

                while (i < n)
                {
                    while (i < n && iswspace(cmd[i]))
                        i++;
                    if (i >= n)
                        break;

                    std::wstring token;
                    bool inQuotes = false;
                    while (i < n && (inQuotes || !iswspace(cmd[i])))
                    {
                        if (cmd[i] == L'"')
                        {
                            inQuotes = !inQuotes;
                            i++;
                            continue;
                        }
                        token += cmd[i];
                        i++;
                    }
                    tokens.push_back(token);
                }

                return tokens;
            }

            bool ToBool(const std::wstring& value)
            {
                return value == L"true" || value == L"1" || value == L"yes";
            }

            void ApplyCommandLineOverrides()
            {
                for (std::wstring token : TokenizeCommandLine(GetCommandLineW()))
                {
                    if (token.size() < 7 || _wcsnicmp(token.c_str(), L"-nihon:", 7) != 0)
                        continue;

                    std::wstring body = token.substr(7);
                    size_t eq = body.find(L'=');
                    std::wstring key = eq == std::wstring::npos ? body : body.substr(0, eq);
                    std::wstring value = eq == std::wstring::npos ? L"true" : body.substr(eq + 1);

                    for (wchar_t& c : key)
                        c = (wchar_t)towlower(c);

                    if (key == L"console")
                        Console = ToBool(value);
                    else if (key == L"manualmapping")
                        ManualMapping = ToBool(value);
                    else if (key == L"redtype")
                        RedType = ParseRedType(value);
                    else if (key == L"redirectmode")
                        Mode = ParseMode(value);
                    else if (key == L"crashreporter")
                        CrashReporter = ToBool(value);
                    else if (key == L"logfile")
                        LogFile = ToBool(value);
                    else if (key == L"backend.url")
                    {
                        BackendUrl = value.find(L"://") == std::wstring::npos ? L"http://" + value : value;
                        SplitBackend(BackendUrl);
                    }
                    else if (key == L"backend.useexternal")
                        BackendUseExternal = ToBool(value);
                    else if (key == L"fortnite.fixmemleak")
                        FixMemLeakFortnite = ToBool(value);
                    else if (key == L"uefn.fixmemleak")
                        FixMemLeakUefn = ToBool(value);
                    else if (key == L"projectplaytime.steamappid")
                        ProjectPlaytimeSteamAppId = value;
                    else if (key == L"projectplaytime.autoloadsteam")
                        ProjectPlaytimeAutoLoadSteam = ToBool(value);
                    else
                        continue;

                    Logger::Info("options", "argument override %ls", token.c_str());
                }
            }
        }

        std::wstring Directory()
        {
            return ModuleDirectory();
        }

        void Load()
        {
            RedirectHosts = DefaultRedirectHosts();
            RedirectPaths = DefaultRedirectPaths();
            RedirectPathsDev = DefaultRedirectPathsDev();
            SplitBackend(BackendUrl);

            std::wstring configPath = ModuleDirectory() + L"config.json";
            std::string json = ReadFileUtf8(configPath);
            if (json.empty())
                Logger::Warn("options", "config.json not found next to module, using defaults");

            if (!json.empty())
            {
                GetBool(json, "console", Console);
                GetBool(json, "manualMapping", ManualMapping);
                GetBool(json, "crashReporter", CrashReporter);
                GetBool(json, "logFile", LogFile);

                std::string modeText;
                if (GetString(json, "redirectMode", modeText))
                    Mode = ParseMode(Widen(modeText));

                std::string backendObj;
                if (GetObjectSlice(json, "backend", backendObj))
                {
                    std::string urlUtf8;
                    if (GetString(backendObj, "url", urlUtf8))
                    {
                        BackendUrl = Widen(urlUtf8);
                        if (BackendUrl.find(L"://") == std::wstring::npos)
                            BackendUrl = L"http://" + BackendUrl;
                        SplitBackend(BackendUrl);
                    }
                    GetBool(backendObj, "useExternal", BackendUseExternal);
                }

                std::string gsObj;
                if (GetObjectSlice(json, "gameserver", gsObj))
                {
                    GetBool(gsObj, "enabled", GameserverEnabled);
                }

                std::string fortniteObj;
                if (GetObjectSlice(json, "fortnite", fortniteObj))
                    GetBool(fortniteObj, "fixMemLeak", FixMemLeakFortnite);

                std::string uefnObj;
                if (GetObjectSlice(json, "uefn", uefnObj))
                {
                    GetBool(uefnObj, "fixMemLeak", FixMemLeakUefn);

                    std::string frontendObj;
                    if (GetObjectSlice(uefnObj, "openFrontend", frontendObj))
                    {
                        GetBool(frontendObj, "enabled", UefnOpenFrontend);
                        std::string text;
                        if (GetString(frontendObj, "map", text) && !text.empty())
                            UefnFrontendMap = Widen(text);
                        std::string delay;
                        if (GetString(frontendObj, "delayMs", delay))
                            UefnOpenDelayMs = atoi(delay.c_str());
                    }
                }

                std::string redType;
                if (GetString(json, "redType", redType))
                    RedType = ParseRedType(Widen(redType));

                if (RedType == RedirectType::RocketLeague)
                {
                    RedirectHosts = DefaultRocketRedirectHosts();
                    RedirectPaths = DefaultRocketRedirectPaths();
                    RedirectPathsDev = DefaultRocketRedirectPathsDev();

                    std::string rocketObj;
                    if (GetObjectSlice(json, "rocket", rocketObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(rocketObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(rocketObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(rocketObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;
                    }
                }
                else if (RedType == RedirectType::Valorant)
                {
                    RedirectHosts = DefaultValorantRedirectHosts();
                    RedirectPaths = DefaultValorantRedirectPaths();
                    RedirectPathsDev = DefaultValorantRedirectPathsDev();

                    std::string valObj;
                    if (GetObjectSlice(json, "valorant", valObj) || GetObjectSlice(json, "shootergame", valObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(valObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(valObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(valObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;
                    }
                }
                else if (RedType == RedirectType::ProjectPlaytime)
                {
                    RedirectHosts = DefaultProjectPlaytimeRedirectHosts();
                    RedirectPaths = DefaultProjectPlaytimeRedirectPaths();
                    RedirectPathsDev = DefaultProjectPlaytimeRedirectPathsDev();

                    std::string pptObj;
                    if (GetObjectSlice(json, "projectplaytime", pptObj) || GetObjectSlice(json, "playtime", pptObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(pptObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(pptObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(pptObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;

                        std::string appId;
                        if (GetString(pptObj, "steamAppId", appId) && !appId.empty())
                            ProjectPlaytimeSteamAppId = Widen(appId);

                        GetBool(pptObj, "autoLoadSteam", ProjectPlaytimeAutoLoadSteam);
                    }
                }
                else
                {
                    std::vector<std::wstring> hosts;
                    if (GetArray(json, "redirectHosts", hosts))
                        RedirectHosts = hosts;

                    std::vector<std::wstring> paths;
                    if (GetArray(json, "redirectPaths", paths))
                        RedirectPaths = paths;

                    std::vector<std::wstring> pathsDev;
                    if (GetArray(json, "redirectPathsDev", pathsDev))
                        RedirectPathsDev = pathsDev;
                }

                Logger::Info("options", "config.json loaded, backend %ls, redtype %s", BackendUrl.c_str(), RedTypeName(RedType));
            }

            RedirectType preOverrideRedType = RedType;
            ApplyCommandLineOverrides();

            if (RedType == RedirectType::RocketLeague && preOverrideRedType != RedirectType::RocketLeague)
            {
                RedirectHosts = DefaultRocketRedirectHosts();
                RedirectPaths = DefaultRocketRedirectPaths();
                RedirectPathsDev = DefaultRocketRedirectPathsDev();

                if (!json.empty())
                {
                    std::string rocketObj;
                    if (GetObjectSlice(json, "rocket", rocketObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(rocketObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(rocketObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(rocketObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;
                    }
                }
            }
            else if (RedType == RedirectType::Valorant && preOverrideRedType != RedirectType::Valorant)
            {
                RedirectHosts = DefaultValorantRedirectHosts();
                RedirectPaths = DefaultValorantRedirectPaths();
                RedirectPathsDev = DefaultValorantRedirectPathsDev();

                if (!json.empty())
                {
                    std::string valObj;
                    if (GetObjectSlice(json, "valorant", valObj) || GetObjectSlice(json, "shootergame", valObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(valObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(valObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(valObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;
                    }
                }
            }

            else if (RedType == RedirectType::ProjectPlaytime && preOverrideRedType != RedirectType::ProjectPlaytime)
            {
                RedirectHosts = DefaultProjectPlaytimeRedirectHosts();
                RedirectPaths = DefaultProjectPlaytimeRedirectPaths();
                RedirectPathsDev = DefaultProjectPlaytimeRedirectPathsDev();

                if (!json.empty())
                {
                    std::string pptObj;
                    if (GetObjectSlice(json, "projectplaytime", pptObj) || GetObjectSlice(json, "playtime", pptObj))
                    {
                        std::vector<std::wstring> hosts;
                        if (GetArray(pptObj, "redirectHosts", hosts))
                            RedirectHosts = hosts;

                        std::vector<std::wstring> paths;
                        if (GetArray(pptObj, "redirectPaths", paths))
                            RedirectPaths = paths;

                        std::vector<std::wstring> pathsDev;
                        if (GetArray(pptObj, "redirectPathsDev", pathsDev))
                            RedirectPathsDev = pathsDev;

                        std::string appId;
                        if (GetString(pptObj, "steamAppId", appId) && !appId.empty())
                            ProjectPlaytimeSteamAppId = Widen(appId);

                        GetBool(pptObj, "autoLoadSteam", ProjectPlaytimeAutoLoadSteam);
                    }
                }
            }

            Logger::Info("options", "resolved, backend %ls, redtype %s, mode %s, external %s", BackendUrl.c_str(),
                         RedTypeName(RedType), ModeName(Mode),
                         BackendUseExternal ? "true" : "false");
        }
    }
}

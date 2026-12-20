#include "Options.h"
#include "Logger.h"
#include <cctype>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Nihon
{
    namespace Options
    {
        namespace
        {
            std::string g_packageName;
            std::string g_moduleDir;
            std::string g_dataDir;

            bool DirWritable(const std::string& path)
            {
                if (path.empty())
                    return false;
                struct stat st{};
                if (stat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
                    return false;
                return access(path.c_str(), W_OK | X_OK) == 0;
            }

            std::string ReadFileText(const std::string& path)
            {
                std::ifstream file(path, std::ios::binary);
                if (!file)
                    return "";
                std::ostringstream buffer;
                buffer << file.rdbuf();
                return buffer.str();
            }

            void DetectPaths()
            {
                if (g_packageName.empty())
                {
                    std::ifstream cmd("/proc/self/cmdline", std::ios::binary);
                    if (cmd)
                    {
                        std::string raw;
                        std::getline(cmd, raw, '\0');
                        // Strip process suffix like :UE4 or :push if present
                        size_t colon = raw.find(':');
                        g_packageName = colon == std::string::npos ? raw : raw.substr(0, colon);
                    }
                }

                if (g_moduleDir.empty())
                {
                    Dl_info info{};
                    if (dladdr((void*)&DetectPaths, &info) && info.dli_fname)
                    {
                        std::string full(info.dli_fname);
                        size_t slash = full.find_last_of('/');
                        if (slash != std::string::npos)
                            g_moduleDir = full.substr(0, slash + 1);
                    }
                }

                if (g_dataDir.empty())
                {
                    if (!g_packageName.empty())
                    {
                        const std::string candidates[] = {
                            "/storage/emulated/0/Android/data/" + g_packageName + "/files/",
                            "/sdcard/Android/data/" + g_packageName + "/files/",
                            "/data/data/" + g_packageName + "/files/",
                            "/data/user/0/" + g_packageName + "/files/",
                        };
                        for (const auto& dir : candidates)
                        {
                            if (DirWritable(dir))
                            {
                                g_dataDir = dir;
                                break;
                            }
                        }
                    }

                    if (g_dataDir.empty() && DirWritable("/data/local/tmp/"))
                        g_dataDir = "/data/local/tmp/";
                }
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
                size_t pos = 0;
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
                size_t pos = 0;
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
                size_t pos = 0;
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

            bool GetArray(const std::string& json, const std::string& key, std::vector<std::string>& out)
            {
                size_t pos = 0;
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
                    out.push_back(json.substr(quoteStart + 1, quoteEnd - quoteStart - 1));
                    cursor = quoteEnd + 1;
                }
                return true;
            }

            void SplitBackend(const std::string& url)
            {
                size_t schemeEnd = url.find("://");
                size_t hostStart = schemeEnd == std::string::npos ? 0 : schemeEnd + 3;
                size_t pathStart = url.find('/', hostStart);
                std::string authority = url.substr(hostStart, pathStart == std::string::npos ? std::string::npos : pathStart - hostStart);

                size_t portSep = authority.rfind(':');
                size_t bracket = authority.rfind(']');
                if (portSep == std::string::npos || (bracket != std::string::npos && portSep < bracket))
                {
                    BackendHost = authority;
                    return;
                }

                BackendHost = authority.substr(0, portSep);
                int parsed = std::atoi(authority.substr(portSep + 1).c_str());
                BackendPort = parsed > 0 ? parsed : 8080;
            }

            std::vector<std::string> DefaultRedirectHosts()
            {
                return {
                    "ol.epicgames.com",
                    "ol.epicgames.net",
                    "on.epicgames.com",
                    "game-social.epicgames.com",
                    "ak.epicgames.com",
                    "epicgames.dev",
                    "superawesome.com"
                };
            }

            std::vector<std::string> DefaultRedirectPaths()
            {
                return {
                    "/fortnite/api/v2/versioncheck/",
                    "/fortnite/api/game/v2/profile/",
                    "/content/api/pages/",
                    "/affiliate/api/public/affiliates/slug",
                    "/socialban/api/public/v1",
                    "/fortnite/api/cloudstorage/system"
                };
            }

            std::vector<std::string> DefaultRedirectPathsDev()
            {
                return {
                    "/fortnite/api/game/v2/profile/",
                    "/affiliate/api/public/affiliates/slug",
                    "/content/api/pages/"
                };
            }

            RedirectMode ParseMode(const std::string& value)
            {
                if (strcasecmp(value.c_str(), "hybrid") == 0)
                    return RedirectMode::Hybrid;
                if (strcasecmp(value.c_str(), "dev") == 0)
                    return RedirectMode::Dev;
                if (strcasecmp(value.c_str(), "all") == 0)
                    return RedirectMode::All;
                return RedirectMode::Default;
            }

            const char* ModeName(RedirectMode mode)
            {
                switch (mode)
                {
                case RedirectMode::Hybrid: return "hybrid";
                case RedirectMode::Dev: return "dev";
                case RedirectMode::All: return "all";
                default: return "default";
                }
            }

            std::vector<std::string> TokenizeCommandLine(const std::string& cmd)
            {
                std::vector<std::string> tokens;
                size_t i = 0, n = cmd.size();

                while (i < n)
                {
                    while (i < n && std::isspace((unsigned char)cmd[i]))
                        i++;
                    if (i >= n)
                        break;

                    std::string token;
                    bool inQuotes = false;
                    while (i < n && (inQuotes || !std::isspace((unsigned char)cmd[i])))
                    {
                        if (cmd[i] == '"')
                        {
                            inQuotes = !inQuotes;
                            i++;
                            continue;
                        }
                        token += cmd[i];
                        i++;
                    }
                    tokens.push_back(std::move(token));
                }

                return tokens;
            }

            bool ToBool(const std::string& value)
            {
                return strcasecmp(value.c_str(), "true") == 0 || value == "1" || strcasecmp(value.c_str(), "yes") == 0;
            }

            void ApplyCommandLineOverrides()
            {
                std::vector<std::string> cmdPaths;
                if (!g_packageName.empty())
                {
                    cmdPaths.push_back("/storage/emulated/0/Android/data/" + g_packageName + "/files/UE4CommandLine.txt");
                    cmdPaths.push_back("/storage/emulated/0/Android/data/" + g_packageName + "/files/UECommandLine.txt");
                    cmdPaths.push_back("/data/data/" + g_packageName + "/files/UE4CommandLine.txt");
                }
                cmdPaths.push_back("/storage/emulated/0/UnrealGame/FortniteGame/FortniteGame/Saved/Config/Android/UECommandLine.txt");
                cmdPaths.push_back("/storage/emulated/0/UE4Game/FortniteGame/FortniteGame/Saved/Config/Android/UE4CommandLine.txt");

                std::string cmdContent;
                for (const auto& p : cmdPaths)
                {
                    cmdContent = ReadFileText(p);
                    if (!cmdContent.empty())
                        break;
                }
                if (cmdContent.empty())
                    return;

                for (const std::string& token : TokenizeCommandLine(cmdContent))
                {
                    if (token.size() < 7 || strncasecmp(token.c_str(), "-nihon:", 7) != 0)
                        continue;

                    std::string body = token.substr(7);
                    size_t eq = body.find('=');
                    std::string key = eq == std::string::npos ? body : body.substr(0, eq);
                    std::string value = eq == std::string::npos ? "true" : body.substr(eq + 1);

                    for (char& c : key)
                        c = (char)std::tolower((unsigned char)c);

                    if (key == "console")
                        Console = ToBool(value);
                    else if (key == "redirectmode")
                        Mode = ParseMode(value);
                    else if (key == "crashreporter")
                        CrashReporter = ToBool(value);
                    else if (key == "logfile")
                        LogFile = ToBool(value);
                    else if (key == "backend.url")
                    {
                        BackendUrl = value.find("://") == std::string::npos ? "http://" + value : value;
                        SplitBackend(BackendUrl);
                    }
                    else if (key == "backend.useexternal")
                        BackendUseExternal = ToBool(value);
                    else if (key == "fortnite.fixmemleak")
                        FixMemLeakFortnite = ToBool(value);
                    else if (key == "partyhub.loginurl")
                        LoginUrl = value;
                    else if (key == "partyhub.registerurl")
                        RegisterUrl = value;
                    else
                        continue;

                    Logger::Info("options", "argument override %s", token.c_str());
                }
            }
        }

        std::string Directory()
        {
            DetectPaths();
            return g_dataDir;
        }

        std::string ModuleDirectory()
        {
            DetectPaths();
            return g_moduleDir;
        }

        const std::string& PackageName()
        {
            DetectPaths();
            return g_packageName;
        }

        void Load()
        {
            DetectPaths();

            RedirectHosts = DefaultRedirectHosts();
            RedirectPaths = DefaultRedirectPaths();
            RedirectPathsDev = DefaultRedirectPathsDev();
            SplitBackend(BackendUrl);

            std::vector<std::string> configPaths;
            if (!g_packageName.empty())
            {
                configPaths.push_back("/storage/emulated/0/Android/data/" + g_packageName + "/files/nihon_config.json");
                configPaths.push_back("/storage/emulated/0/Android/data/" + g_packageName + "/files/config.json");
                configPaths.push_back("/data/data/" + g_packageName + "/files/nihon_config.json");
                configPaths.push_back("/data/data/" + g_packageName + "/files/config.json");
            }
            if (!g_moduleDir.empty())
            {
                configPaths.push_back(g_moduleDir + "nihon_config.json");
                configPaths.push_back(g_moduleDir + "config.json");
            }
            configPaths.push_back("/data/local/tmp/nihon_config.json");

            std::string json;
            std::string loadedPath;
            for (const auto& path : configPaths)
            {
                json = ReadFileText(path);
                if (!json.empty())
                {
                    loadedPath = path;
                    break;
                }
            }

            if (json.empty())
            {
                Logger::Info("options", "no runtime config.json found, using compiled defaults");
            }
            else
            {
                GetBool(json, "console", Console);
                GetBool(json, "crashReporter", CrashReporter);
                GetBool(json, "logFile", LogFile);

                std::string modeText;
                if (GetString(json, "redirectMode", modeText))
                    Mode = ParseMode(modeText);

                std::string backendObj;
                if (GetObjectSlice(json, "backend", backendObj))
                {
                    std::string urlUtf8;
                    if (GetString(backendObj, "url", urlUtf8))
                    {
                        BackendUrl = urlUtf8.find("://") == std::string::npos ? "http://" + urlUtf8 : urlUtf8;
                        SplitBackend(BackendUrl);
                    }
                    GetBool(backendObj, "useExternal", BackendUseExternal);
                }

                std::string fortniteObj;
                if (GetObjectSlice(json, "fortnite", fortniteObj))
                    GetBool(fortniteObj, "fixMemLeak", FixMemLeakFortnite);

                std::string partyhubObj;
                if (GetObjectSlice(json, "partyhub", partyhubObj))
                {
                    std::string val;
                    if (GetString(partyhubObj, "loginUrl", val) && !val.empty())
                        LoginUrl = val;
                    if (GetString(partyhubObj, "registerUrl", val) && !val.empty())
                        RegisterUrl = val;
                }

                std::vector<std::string> hosts;
                if (GetArray(json, "redirectHosts", hosts))
                    RedirectHosts = hosts;

                std::vector<std::string> paths;
                if (GetArray(json, "redirectPaths", paths))
                    RedirectPaths = paths;

                std::vector<std::string> pathsDev;
                if (GetArray(json, "redirectPathsDev", pathsDev))
                    RedirectPathsDev = pathsDev;

                Logger::Info("options", "loaded config from %s", loadedPath.c_str());
            }

            ApplyCommandLineOverrides();

            Logger::Info("options", "resolved: pkg=%s backend=%s mode=%s",
                         g_packageName.empty() ? "unknown" : g_packageName.c_str(),
                         BackendUrl.c_str(),
                         ModeName(Mode));
        }
    }
}

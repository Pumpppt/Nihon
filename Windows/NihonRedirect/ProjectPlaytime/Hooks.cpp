#include "../Engine/pch.h"
#include "Hooks.h"
#include "../Engine/Unreal.h"
#include "../FortniteGame/CurlFallback.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Logger.h"
#include "../Engine/Redirection.h"
#include "../Engine/Dumper.h"
#include "../Engine/Stage.h"
#include "../Engine/GameserverBridge.h"
#include "../CrashReporter/Public/CrashReporter.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace Nihon
{
    namespace ProjectPlaytime
    {
        namespace
        {
            // =========================================================================
            // Steamworks SDK v1.51 Types & ABI (MSVC x64)
            // =========================================================================

            using HSteamPipe = int32_t;
            using HSteamUser = int32_t;
            using AppId_t = uint32_t;
            using DepotId_t = uint32_t;
            using HAuthTicket = uint32_t;
            using SteamAPICall_t = uint64_t;
            using SteamInventoryResult_t = int32_t;
            using SteamItemInstanceID_t = uint64_t;
            using SteamItemDef_t = int32_t;
            using FriendsGroupID_t = int16_t;
            using HServerListRequest = void*;
            using HServerQuery = int32_t;
            using SNetSocket_t = uint32_t;
            using SNetListenSocket_t = uint32_t;

            // Non-POD struct with user-defined constructor matches Steamworks CSteamID
            // MSVC x64 sret ABI (hidden return pointer in RDX, returned in RAX).
            struct CSteamID
            {
                uint64_t m_steamid;

                CSteamID() : m_steamid(0) {}
                explicit CSteamID(uint64_t id) : m_steamid(id) {}
            };

            struct CGameID
            {
                uint64_t m_ulGameID;

                CGameID() : m_ulGameID(0) {}
                explicit CGameID(uint64_t id) : m_ulGameID(id) {}
            };

            constexpr int k_EResultOK = 1;
            constexpr int k_EResultFail = 2;
            constexpr int k_EUniversePublic = 1;
            constexpr int k_EPersonaStateOnline = 1;
            constexpr int k_EBeginAuthSessionResultOK = 0;
            constexpr int k_EUserHasLicenseResultHasLicense = 0;
            constexpr uint8_t k_ECallbackFlagsRegistered = 0x01;

            // Callback IDs (Steamworks SDK v1.51)
            constexpr int k_iSteamServersConnected = 101;
            constexpr int k_iEncryptedAppTicketResponse = 154;
            constexpr int k_iGetAuthSessionTicketResponse = 163;
            constexpr int k_iSetPersonaNameResponse = 347;
            constexpr int k_iLobbyEnter = 504;
            constexpr int k_iLobbyMatchList = 510;
            constexpr int k_iLobbyCreated = 513;
            constexpr int k_iUserStatsReceived = 1101;
            constexpr int k_iUserStatsStored = 1102;
            constexpr int k_iNumberOfCurrentPlayers = 1107;
            constexpr int k_iSteamInventoryResultReady = 4700;
            constexpr int k_iSteamInventoryFullUpdate = 4701;
            constexpr int k_iSteamInventoryDefinitionUpdate = 4702;

            // Exact MSVC x64 vtable order for Steamworks CCallbackBase
            class CCallbackBase
            {
            public:
                virtual void Run(void* pvParam) = 0;
                virtual void Run(void* pvParam, bool bIOFailure, SteamAPICall_t hSteamAPICall) = 0;
                virtual int GetCallbackSizeBytes() = 0;

                uint8_t m_nCallbackFlags;
                int m_iCallback;
            };

#pragma pack(push, 8)
            struct SteamServersConnected_t
            {
                uint8_t m_dummy;
            };

            struct GetAuthSessionTicketResponse_t
            {
                HAuthTicket m_hAuthTicket;
                int m_eResult;
            };

            struct EncryptedAppTicketResponse_t
            {
                int m_eResult;
            };

            struct SetPersonaNameResponse_t
            {
                bool m_bSuccess;
                bool m_bLocalSuccess;
                int m_result;
            };

            struct LobbyEnter_t
            {
                uint64_t m_ulSteamIDLobby;
                uint32_t m_rgfChatPermissions;
                bool m_bLocked;
                uint32_t m_EChatRoomEnterResponse;
            };

            struct LobbyMatchList_t
            {
                uint32_t m_nLobbiesMatching;
            };

            struct LobbyCreated_t
            {
                int m_eResult;
                uint64_t m_ulSteamIDLobby;
            };

            struct UserStatsReceived_t
            {
                uint64_t m_nGameID;
                int m_eResult;
                uint64_t m_steamIDUser;
            };

            struct UserStatsStored_t
            {
                uint64_t m_nGameID;
                int m_eResult;
            };

            struct NumberOfCurrentPlayers_t
            {
                uint8_t m_bSuccess;
                int32_t m_cPlayers;
            };

            struct SteamInventoryResultReady_t
            {
                SteamInventoryResult_t m_handle;
                int m_result;
            };

            struct SteamInventoryFullUpdate_t
            {
                SteamInventoryResult_t m_handle;
            };

            struct SteamInventoryDefinitionUpdate_t
            {
                uint8_t m_dummy;
            };
#pragma pack(pop)

            // =========================================================================
            // Steam Emulator Global State
            // =========================================================================

            struct PendingCallback
            {
                int callbackId = 0;
                std::vector<uint8_t> data;
            };

            struct PendingCallResult
            {
                SteamAPICall_t apiCall = 0;
                int callbackId = 0;
                std::vector<uint8_t> data;
            };

            struct CallResultRegistration
            {
                SteamAPICall_t apiCall = 0;
                CCallbackBase* callback = nullptr;
            };

            struct EmulatedLobby
            {
                uint64_t id = 0;
                uint64_t owner = 0;
                int maxMembers = 7;
                int lobbyType = 2;
                bool joinable = true;
                uint32_t gameServerIp = 0;
                uint16_t gameServerPort = 0;
                uint64_t gameServerSteamId = 0;
                std::map<std::string, std::string> data;
                std::map<uint64_t, std::map<std::string, std::string>> memberData;
            };

            struct SteamState
            {
                CRITICAL_SECTION lock{};
                bool lockReady = false;
                bool initialized = false;
                bool gameServerInitialized = false;
                ULONGLONG startTick = 0;

                AppId_t appId = 1961460;
                uint64_t steamId = 76561198000001961ULL;
                uint64_t gameServerSteamId = 90071992547409921ULL;
                std::string username = "NihonPlayer";
                std::string installDir;

                uintptr_t contextCounter = 1;
                std::atomic<uint32_t> nextAuthTicket{1};
                std::atomic<uint64_t> nextApiCall{1};
                std::atomic<int32_t> nextInventoryResult{1};
                std::atomic<uint64_t> nextLobbySeq{1};

                std::vector<CCallbackBase*> callbacks;
                std::vector<CallResultRegistration> callResults;
                std::vector<PendingCallback> pendingCallbacks;
                std::vector<PendingCallResult> pendingCallResults;
                std::map<SteamAPICall_t, PendingCallResult> completedCalls;

                std::map<std::string, std::string> richPresence;
                std::map<std::string, int32_t> intStats;
                std::map<std::string, float> floatStats;
                std::map<std::string, bool> achievements;
                std::map<uint64_t, EmulatedLobby> lobbies;
                std::vector<uint8_t> encryptedAppTicket;
            };

            SteamState g_steam;

            struct ScopedCsLock
            {
                CRITICAL_SECTION* cs = nullptr;
                explicit ScopedCsLock(CRITICAL_SECTION& c) : cs(&c)
                {
                    if (g_steam.lockReady)
                        EnterCriticalSection(cs);
                }
                ~ScopedCsLock()
                {
                    if (g_steam.lockReady && cs)
                        LeaveCriticalSection(cs);
                }
            };

            // =========================================================================
            // Helpers: Path, Username, SteamID, Callback Queue
            // =========================================================================

            std::wstring ExecutableDirectory()
            {
                wchar_t path[MAX_PATH]{};
                DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
                if (len == 0 || len >= MAX_PATH)
                    return L"";
                std::wstring full(path, len);
                size_t slash = full.find_last_of(L"\\/");
                return slash == std::wstring::npos ? L"" : full.substr(0, slash + 1);
            }

            std::string WideToUtf8(const std::wstring& wide)
            {
                if (wide.empty())
                    return "";
                int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), nullptr, 0, nullptr, nullptr);
                if (needed <= 0)
                    return "";
                std::string out((size_t)needed, '\0');
                WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), out.data(), needed, nullptr, nullptr);
                return out;
            }

            std::string TrimAscii(const std::string& s)
            {
                size_t start = 0;
                while (start < s.size() && (unsigned char)s[start] <= ' ')
                    start++;
                size_t end = s.size();
                while (end > start && (unsigned char)s[end - 1] <= ' ')
                    end--;
                return s.substr(start, end - start);
            }

            bool FileExistsW(const std::wstring& path)
            {
                DWORD attrs = GetFileAttributesW(path.c_str());
                return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
            }

            uint32_t Fnv1a32(const std::string& s)
            {
                uint32_t h = 2166136261u;
                for (unsigned char c : s)
                {
                    h ^= c;
                    h *= 16777619u;
                }
                return h;
            }

            bool ReadJsonStringField(const std::string& json, const char* key, std::string& out)
            {
                std::string needle = std::string("\"") + key + "\"";
                size_t pos = json.find(needle);
                if (pos == std::string::npos)
                    return false;
                pos += needle.size();
                while (pos < json.size() && (unsigned char)json[pos] <= ' ')
                    pos++;
                if (pos >= json.size() || json[pos] != ':')
                    return false;
                pos++;
                while (pos < json.size() && (unsigned char)json[pos] <= ' ')
                    pos++;
                if (pos >= json.size() || json[pos] != '"')
                    return false;
                pos++;
                size_t end = json.find('"', pos);
                if (end == std::string::npos)
                    return false;
                out = json.substr(pos, end - pos);
                return !out.empty();
            }

            bool ReadConfigSection(const std::string& json, const char* sectionKey, std::string& out)
            {
                std::string needle = std::string("\"") + sectionKey + "\"";
                size_t pos = json.find(needle);
                if (pos == std::string::npos)
                    return false;
                pos = json.find('{', pos + needle.size());
                if (pos == std::string::npos)
                    return false;
                int depth = 0;
                size_t start = pos;
                for (size_t i = pos; i < json.size(); ++i)
                {
                    if (json[i] == '{')
                        depth++;
                    else if (json[i] == '}')
                    {
                        depth--;
                        if (depth == 0)
                        {
                            out = json.substr(start, i - start + 1);
                            return true;
                        }
                    }
                }
                return false;
            }

            std::string ReadSmallTextFile(const std::wstring& path)
            {
                std::ifstream f(path, std::ios::binary);
                if (!f)
                    return "";
                std::ostringstream ss;
                ss << f.rdbuf();
                return ss.str();
            }

            bool ParseCommandLineValue(const wchar_t* prefix, std::string& out)
            {
                const wchar_t* cmd = GetCommandLineW();
                if (!cmd)
                    return false;
                std::wstring line(cmd);
                size_t prefLen = wcslen(prefix);
                for (size_t i = 0; i < line.size();)
                {
                    while (i < line.size() && iswspace(line[i]))
                        i++;
                    if (i >= line.size())
                        break;
                    std::wstring tok;
                    bool inQuotes = false;
                    while (i < line.size() && (inQuotes || !iswspace(line[i])))
                    {
                        if (line[i] == L'"')
                        {
                            inQuotes = !inQuotes;
                            i++;
                            continue;
                        }
                        tok += line[i++];
                    }
                    if (tok.size() > prefLen && _wcsnicmp(tok.c_str(), prefix, prefLen) == 0)
                    {
                        std::string val = TrimAscii(WideToUtf8(tok.substr(prefLen)));
                        if (!val.empty())
                        {
                            out = val;
                            return true;
                        }
                    }
                }
                return false;
            }

            bool ReadEnvUtf8(const wchar_t* name, std::string& out)
            {
                wchar_t buf[256]{};
                DWORD len = GetEnvironmentVariableW(name, buf, (DWORD)std::size(buf));
                if (len == 0 || len >= std::size(buf))
                    return false;
                std::string val = TrimAscii(WideToUtf8(std::wstring(buf, len)));
                if (val.empty())
                    return false;
                out = val;
                return true;
            }

            void ResolveSteamIdentity()
            {
                if (!Options::ProjectPlaytimeSteamAppId.empty())
                {
                    unsigned long parsed = wcstoul(Options::ProjectPlaytimeSteamAppId.c_str(), nullptr, 10);
                    if (parsed > 0)
                        g_steam.appId = (AppId_t)parsed;
                }

                std::string resolvedName;
                std::string resolvedSteamId;

                // 1. Command-line overrides
                if (!ParseCommandLineValue(L"-nihon:projectplaytime.steamusername=", resolvedName) &&
                    !ParseCommandLineValue(L"-nihon:projectplaytime.username=", resolvedName) &&
                    !ParseCommandLineValue(L"-steamusername=", resolvedName) &&
                    !ParseCommandLineValue(L"-username=", resolvedName) &&
                    !ParseCommandLineValue(L"-name=", resolvedName))
                {
                    // 2. Environment variables
                    if (!ReadEnvUtf8(L"NIHON_STEAM_USERNAME", resolvedName))
                        ReadEnvUtf8(L"STEAM_USERNAME", resolvedName);
                }

                if (!ParseCommandLineValue(L"-nihon:projectplaytime.steamid=", resolvedSteamId) &&
                    !ParseCommandLineValue(L"-steamid=", resolvedSteamId))
                {
                    ReadEnvUtf8(L"NIHON_STEAM_ID", resolvedSteamId);
                }

                // 3. config.json -> projectplaytime.steamUsername / username / steamId
                if (resolvedName.empty() || resolvedSteamId.empty())
                {
                    std::string cfg = ReadSmallTextFile(Options::Directory() + L"config.json");
                    if (!cfg.empty())
                    {
                        std::string pptSection;
                        if (ReadConfigSection(cfg, "projectplaytime", pptSection) ||
                            ReadConfigSection(cfg, "playtime", pptSection))
                        {
                            if (resolvedName.empty())
                            {
                                if (!ReadJsonStringField(pptSection, "steamUsername", resolvedName))
                                    ReadJsonStringField(pptSection, "username", resolvedName);
                            }
                            if (resolvedSteamId.empty())
                                ReadJsonStringField(pptSection, "steamId", resolvedSteamId);
                        }
                    }
                }

                // 4. Optional steam_username.txt next to DLL or EXE
                if (resolvedName.empty())
                {
                    const std::wstring nameFiles[] = {
                        Options::Directory() + L"steam_username.txt",
                        ExecutableDirectory() + L"steam_username.txt",
                    };
                    for (const auto& p : nameFiles)
                    {
                        std::string txt = TrimAscii(ReadSmallTextFile(p));
                        if (!txt.empty())
                        {
                            size_t nl = txt.find_first_of("\r\n");
                            if (nl != std::string::npos)
                                txt = TrimAscii(txt.substr(0, nl));
                            if (!txt.empty())
                            {
                                resolvedName = txt;
                                break;
                            }
                        }
                    }
                }

                if (!resolvedName.empty())
                    g_steam.username = resolvedName;

                if (!resolvedSteamId.empty())
                {
                    unsigned long long parsedId = strtoull(resolvedSteamId.c_str(), nullptr, 10);
                    if (parsedId >= 76561197960265728ULL)
                        g_steam.steamId = parsedId;
                }
                else
                {
                    uint32_t accountId = (Fnv1a32(g_steam.username) & 0x0FFFFFFFu) | 1u;
                    g_steam.steamId = 76561197960265728ULL + accountId;
                }

                g_steam.installDir = WideToUtf8(ExecutableDirectory());
                if (!g_steam.installDir.empty() &&
                    (g_steam.installDir.back() == '\\' || g_steam.installDir.back() == '/'))
                    g_steam.installDir.pop_back();
            }

            template <typename T>
            void QueueCallback(int callbackId, const T& payload)
            {
                PendingCallback item;
                item.callbackId = callbackId;
                item.data.resize(sizeof(T));
                memcpy(item.data.data(), &payload, sizeof(T));

                ScopedCsLock guard(g_steam.lock);
                g_steam.pendingCallbacks.push_back(std::move(item));
            }

            template <typename T>
            SteamAPICall_t QueueCallResult(int callbackId, const T& payload)
            {
                SteamAPICall_t handle = g_steam.nextApiCall.fetch_add(1);
                PendingCallResult item;
                item.apiCall = handle;
                item.callbackId = callbackId;
                item.data.resize(sizeof(T));
                memcpy(item.data.data(), &payload, sizeof(T));

                ScopedCsLock guard(g_steam.lock);
                g_steam.completedCalls[handle] = item;
                g_steam.pendingCallResults.push_back(std::move(item));
                return handle;
            }

            void InitSteamEmulatorState()
            {
                if (!g_steam.lockReady)
                {
                    InitializeCriticalSection(&g_steam.lock);
                    g_steam.lockReady = true;
                    g_steam.startTick = GetTickCount64();
                }
                ResolveSteamIdentity();
            }

            // =========================================================================
            // Generic Fallback Interface (safe 128-slot vtable for minor interfaces)
            // =========================================================================

            class EmulatedGenericInterface
            {
            public:
                virtual uintptr_t Stub00() { return 0; }
                virtual uintptr_t Stub01() { return 0; }
                virtual uintptr_t Stub02() { return 0; }
                virtual uintptr_t Stub03() { return 0; }
                virtual uintptr_t Stub04() { return 0; }
                virtual uintptr_t Stub05() { return 0; }
                virtual uintptr_t Stub06() { return 0; }
                virtual uintptr_t Stub07() { return 0; }
                virtual uintptr_t Stub08() { return 0; }
                virtual uintptr_t Stub09() { return 0; }
                virtual uintptr_t Stub10() { return 0; }
                virtual uintptr_t Stub11() { return 0; }
                virtual uintptr_t Stub12() { return 0; }
                virtual uintptr_t Stub13() { return 0; }
                virtual uintptr_t Stub14() { return 0; }
                virtual uintptr_t Stub15() { return 0; }
                virtual uintptr_t Stub16() { return 0; }
                virtual uintptr_t Stub17() { return 0; }
                virtual uintptr_t Stub18() { return 0; }
                virtual uintptr_t Stub19() { return 0; }
                virtual uintptr_t Stub20() { return 0; }
                virtual uintptr_t Stub21() { return 0; }
                virtual uintptr_t Stub22() { return 0; }
                virtual uintptr_t Stub23() { return 0; }
                virtual uintptr_t Stub24() { return 0; }
                virtual uintptr_t Stub25() { return 0; }
                virtual uintptr_t Stub26() { return 0; }
                virtual uintptr_t Stub27() { return 0; }
                virtual uintptr_t Stub28() { return 0; }
                virtual uintptr_t Stub29() { return 0; }
                virtual uintptr_t Stub30() { return 0; }
                virtual uintptr_t Stub31() { return 0; }
                virtual uintptr_t Stub32() { return 0; }
                virtual uintptr_t Stub33() { return 0; }
                virtual uintptr_t Stub34() { return 0; }
                virtual uintptr_t Stub35() { return 0; }
                virtual uintptr_t Stub36() { return 0; }
                virtual uintptr_t Stub37() { return 0; }
                virtual uintptr_t Stub38() { return 0; }
                virtual uintptr_t Stub39() { return 0; }
                virtual uintptr_t Stub40() { return 0; }
                virtual uintptr_t Stub41() { return 0; }
                virtual uintptr_t Stub42() { return 0; }
                virtual uintptr_t Stub43() { return 0; }
                virtual uintptr_t Stub44() { return 0; }
                virtual uintptr_t Stub45() { return 0; }
                virtual uintptr_t Stub46() { return 0; }
                virtual uintptr_t Stub47() { return 0; }
                virtual uintptr_t Stub48() { return 0; }
                virtual uintptr_t Stub49() { return 0; }
                virtual uintptr_t Stub50() { return 0; }
                virtual uintptr_t Stub51() { return 0; }
                virtual uintptr_t Stub52() { return 0; }
                virtual uintptr_t Stub53() { return 0; }
                virtual uintptr_t Stub54() { return 0; }
                virtual uintptr_t Stub55() { return 0; }
                virtual uintptr_t Stub56() { return 0; }
                virtual uintptr_t Stub57() { return 0; }
                virtual uintptr_t Stub58() { return 0; }
                virtual uintptr_t Stub59() { return 0; }
                virtual uintptr_t Stub60() { return 0; }
                virtual uintptr_t Stub61() { return 0; }
                virtual uintptr_t Stub62() { return 0; }
                virtual uintptr_t Stub63() { return 0; }
                virtual uintptr_t Stub64() { return 0; }
                virtual uintptr_t Stub65() { return 0; }
                virtual uintptr_t Stub66() { return 0; }
                virtual uintptr_t Stub67() { return 0; }
                virtual uintptr_t Stub68() { return 0; }
                virtual uintptr_t Stub69() { return 0; }
                virtual uintptr_t Stub70() { return 0; }
                virtual uintptr_t Stub71() { return 0; }
                virtual uintptr_t Stub72() { return 0; }
                virtual uintptr_t Stub73() { return 0; }
                virtual uintptr_t Stub74() { return 0; }
                virtual uintptr_t Stub75() { return 0; }
                virtual uintptr_t Stub76() { return 0; }
                virtual uintptr_t Stub77() { return 0; }
                virtual uintptr_t Stub78() { return 0; }
                virtual uintptr_t Stub79() { return 0; }
                virtual uintptr_t Stub80() { return 0; }
                virtual uintptr_t Stub81() { return 0; }
                virtual uintptr_t Stub82() { return 0; }
                virtual uintptr_t Stub83() { return 0; }
                virtual uintptr_t Stub84() { return 0; }
                virtual uintptr_t Stub85() { return 0; }
                virtual uintptr_t Stub86() { return 0; }
                virtual uintptr_t Stub87() { return 0; }
                virtual uintptr_t Stub88() { return 0; }
                virtual uintptr_t Stub89() { return 0; }
                virtual uintptr_t Stub90() { return 0; }
                virtual uintptr_t Stub91() { return 0; }
                virtual uintptr_t Stub92() { return 0; }
                virtual uintptr_t Stub93() { return 0; }
                virtual uintptr_t Stub94() { return 0; }
                virtual uintptr_t Stub95() { return 0; }
                virtual uintptr_t Stub96() { return 0; }
                virtual uintptr_t Stub97() { return 0; }
                virtual uintptr_t Stub98() { return 0; }
                virtual uintptr_t Stub99() { return 0; }
                virtual uintptr_t Stub100() { return 0; }
                virtual uintptr_t Stub101() { return 0; }
                virtual uintptr_t Stub102() { return 0; }
                virtual uintptr_t Stub103() { return 0; }
                virtual uintptr_t Stub104() { return 0; }
                virtual uintptr_t Stub105() { return 0; }
                virtual uintptr_t Stub106() { return 0; }
                virtual uintptr_t Stub107() { return 0; }
                virtual uintptr_t Stub108() { return 0; }
                virtual uintptr_t Stub109() { return 0; }
                virtual uintptr_t Stub110() { return 0; }
                virtual uintptr_t Stub111() { return 0; }
                virtual uintptr_t Stub112() { return 0; }
                virtual uintptr_t Stub113() { return 0; }
                virtual uintptr_t Stub114() { return 0; }
                virtual uintptr_t Stub115() { return 0; }
                virtual uintptr_t Stub116() { return 0; }
                virtual uintptr_t Stub117() { return 0; }
                virtual uintptr_t Stub118() { return 0; }
                virtual uintptr_t Stub119() { return 0; }
                virtual uintptr_t Stub120() { return 0; }
                virtual uintptr_t Stub121() { return 0; }
                virtual uintptr_t Stub122() { return 0; }
                virtual uintptr_t Stub123() { return 0; }
                virtual uintptr_t Stub124() { return 0; }
                virtual uintptr_t Stub125() { return 0; }
                virtual uintptr_t Stub126() { return 0; }
                virtual uintptr_t Stub127() { return 0; }
            };

            // =========================================================================
            // ISteamUser (SteamUser021 - 32 slots, verified against Steamv151)
            // =========================================================================

            class EmulatedSteamUser
            {
            public:
                virtual HSteamUser GetHSteamUser() { return 1; }
                virtual bool BLoggedOn() { return true; }
                virtual CSteamID GetSteamID() { return CSteamID(g_steam.steamId); }
                virtual int InitiateGameConnection_DEPRECATED(void*, int, CSteamID, uint32_t, uint16_t, bool) { return 0; }
                virtual void TerminateGameConnection_DEPRECATED(uint32_t, uint16_t) {}
                virtual void TrackAppUsageEvent(CGameID, int, const char*) {}

                virtual bool GetUserDataFolder(char* pchBuffer, int cubBuffer)
                {
                    if (!pchBuffer || cubBuffer <= 0)
                        return false;
                    snprintf(pchBuffer, (size_t)cubBuffer, "%s", g_steam.installDir.c_str());
                    return true;
                }

                virtual void StartVoiceRecording() {}
                virtual void StopVoiceRecording() {}
                virtual int GetAvailableVoice(uint32_t* pcbCompressed, uint32_t* pcbUncompressed, uint32_t)
                {
                    if (pcbCompressed) *pcbCompressed = 0;
                    if (pcbUncompressed) *pcbUncompressed = 0;
                    return 3; // k_EVoiceResultNoData
                }
                virtual int GetVoice(bool, void*, uint32_t, uint32_t* nBytesWritten, bool, void*, uint32_t, uint32_t* nUncompressBytesWritten, uint32_t)
                {
                    if (nBytesWritten) *nBytesWritten = 0;
                    if (nUncompressBytesWritten) *nUncompressBytesWritten = 0;
                    return 3;
                }
                virtual int DecompressVoice(const void*, uint32_t, void*, uint32_t, uint32_t* nBytesWritten, uint32_t)
                {
                    if (nBytesWritten) *nBytesWritten = 0;
                    return 3;
                }
                virtual uint32_t GetVoiceOptimalSampleRate() { return 24000; }

                virtual HAuthTicket GetAuthSessionTicket(void* pTicket, int cbMaxTicket, uint32_t* pcbTicket)
                {
                    HAuthTicket handle = g_steam.nextAuthTicket.fetch_add(1);
                    constexpr uint32_t kTicketSize = 234;
                    uint32_t writeLen = (cbMaxTicket > 0 && (uint32_t)cbMaxTicket < kTicketSize)
                                            ? (uint32_t)cbMaxTicket
                                            : kTicketSize;
                    if (pTicket && writeLen > 0)
                    {
                        uint8_t* dst = (uint8_t*)pTicket;
                        memset(dst, 0, writeLen);
                        if (writeLen >= 24)
                        {
                            *(uint32_t*)(dst + 0) = 20;
                            *(uint32_t*)(dst + 4) = 1;
                            *(uint64_t*)(dst + 8) = g_steam.steamId;
                            *(uint32_t*)(dst + 16) = g_steam.appId;
                            *(uint32_t*)(dst + 20) = handle;

                            if (writeLen >= 34)
                            {
                                memcpy(dst + 24, "NIHON\0", 6);
                                size_t maxName = (size_t)writeLen - 32;
                                size_t nameLen = g_steam.username.size();
                                if (nameLen > maxName)
                                    nameLen = maxName;
                                *(uint16_t*)(dst + 30) = (uint16_t)nameLen;
                                if (nameLen > 0)
                                    memcpy(dst + 32, g_steam.username.data(), nameLen);
                            }
                        }
                    }
                    if (pcbTicket)
                        *pcbTicket = writeLen;

                    GetAuthSessionTicketResponse_t resp{};
                    resp.m_hAuthTicket = handle;
                    resp.m_eResult = k_EResultOK;
                    QueueCallback(k_iGetAuthSessionTicketResponse, resp);

                    Logger::Info("playtime", "ISteamUser::GetAuthSessionTicket -> handle=%u len=%u", handle, writeLen);
                    return handle;
                }

                virtual int BeginAuthSession(const void*, int, CSteamID) { return k_EBeginAuthSessionResultOK; }
                virtual void EndAuthSession(CSteamID) {}
                virtual void CancelAuthTicket(HAuthTicket) {}
                virtual int UserHasLicenseForApp(CSteamID, AppId_t) { return k_EUserHasLicenseResultHasLicense; }
                virtual bool BIsBehindNAT() { return false; }
                virtual void AdvertiseGame(CSteamID, uint32_t, uint16_t) {}

                virtual SteamAPICall_t RequestEncryptedAppTicket(void* pDataToInclude, int cbDataToInclude)
                {
                    {
                        ScopedCsLock guard(g_steam.lock);
                        g_steam.encryptedAppTicket.clear();
                        g_steam.encryptedAppTicket.resize(32, 0);
                        *(uint64_t*)(g_steam.encryptedAppTicket.data() + 0) = g_steam.steamId;
                        *(uint32_t*)(g_steam.encryptedAppTicket.data() + 8) = g_steam.appId;
                        if (pDataToInclude && cbDataToInclude > 0)
                        {
                            const uint8_t* src = (const uint8_t*)pDataToInclude;
                            g_steam.encryptedAppTicket.insert(g_steam.encryptedAppTicket.end(), src, src + cbDataToInclude);
                        }
                    }
                    EncryptedAppTicketResponse_t resp{};
                    resp.m_eResult = k_EResultOK;
                    return QueueCallResult(k_iEncryptedAppTicketResponse, resp);
                }

                virtual bool GetEncryptedAppTicket(void* pTicket, int cbMaxTicket, uint32_t* pcbTicket)
                {
                    ScopedCsLock guard(g_steam.lock);
                    uint32_t sz = (uint32_t)g_steam.encryptedAppTicket.size();
                    if (pcbTicket) *pcbTicket = sz;
                    if (!pTicket || cbMaxTicket <= 0 || sz == 0)
                        return sz > 0;
                    uint32_t copyLen = (uint32_t)cbMaxTicket < sz ? (uint32_t)cbMaxTicket : sz;
                    memcpy(pTicket, g_steam.encryptedAppTicket.data(), copyLen);
                    return true;
                }

                virtual int GetGameBadgeLevel(int, bool) { return 1; }
                virtual int GetPlayerSteamLevel() { return 10; }
                virtual SteamAPICall_t RequestStoreAuthURL(const char* pchRedirectURL)
                {
                    Logger::Info("playtime", "steam url RequestStoreAuthURL -> %s", pchRedirectURL ? pchRedirectURL : "");
                    return g_steam.nextApiCall.fetch_add(1);
                }
                virtual bool BIsPhoneVerified() { return true; }
                virtual bool BIsTwoFactorEnabled() { return true; }
                virtual bool BIsPhoneIdentifying() { return false; }
                virtual bool BIsPhoneRequiringVerification() { return false; }
                virtual SteamAPICall_t GetMarketEligibility() { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t GetDurationControl() { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool BSetDurationControlOnlineState(int) { return true; }
            };

            // =========================================================================
            // ISteamFriends (SteamFriends017 - 76 slots, verified against Steamv151)
            // =========================================================================

            class EmulatedSteamFriends
            {
            public:
                virtual const char* GetPersonaName()
                {
                    return g_steam.username.c_str();
                }

                virtual SteamAPICall_t SetPersonaName(const char* pchPersonaName)
                {
                    if (pchPersonaName && pchPersonaName[0] != '\0')
                    {
                        ScopedCsLock guard(g_steam.lock);
                        g_steam.username = pchPersonaName;
                    }
                    SetPersonaNameResponse_t resp{};
                    resp.m_bSuccess = true;
                    resp.m_bLocalSuccess = true;
                    resp.m_result = k_EResultOK;
                    return QueueCallResult(k_iSetPersonaNameResponse, resp);
                }

                virtual int GetPersonaState() { return k_EPersonaStateOnline; }
                virtual int GetFriendCount(int) { return 0; }
                virtual CSteamID GetFriendByIndex(int, int) { return CSteamID(0); }
                virtual int GetFriendRelationship(CSteamID) { return 0; }
                virtual int GetFriendPersonaState(CSteamID id)
                {
                    return id.m_steamid == g_steam.steamId ? k_EPersonaStateOnline : 0;
                }
                virtual const char* GetFriendPersonaName(CSteamID id)
                {
                    return id.m_steamid == g_steam.steamId ? g_steam.username.c_str() : "Player";
                }
                virtual bool GetFriendGamePlayed(CSteamID, void*) { return false; }
                virtual const char* GetFriendPersonaNameHistory(CSteamID, int) { return ""; }
                virtual int GetFriendSteamLevel(CSteamID id) { return id.m_steamid == g_steam.steamId ? 10 : 1; }
                virtual const char* GetPlayerNickname(CSteamID) { return nullptr; }
                virtual int GetFriendsGroupCount() { return 0; }
                virtual FriendsGroupID_t GetFriendsGroupIDByIndex(int) { return -1; }
                virtual const char* GetFriendsGroupName(FriendsGroupID_t) { return ""; }
                virtual int GetFriendsGroupMembersCount(FriendsGroupID_t) { return 0; }
                virtual void GetFriendsGroupMembersList(FriendsGroupID_t, CSteamID*, int) {}
                virtual bool HasFriend(CSteamID, int) { return false; }
                virtual int GetClanCount() { return 0; }
                virtual CSteamID GetClanByIndex(int) { return CSteamID(0); }
                virtual const char* GetClanName(CSteamID) { return ""; }
                virtual const char* GetClanTag(CSteamID) { return ""; }
                virtual bool GetClanActivityCounts(CSteamID, int*, int*, int*) { return false; }
                virtual SteamAPICall_t DownloadClanActivityCounts(CSteamID*, int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual int GetFriendCountFromSource(CSteamID) { return 0; }
                virtual CSteamID GetFriendFromSourceByIndex(CSteamID, int) { return CSteamID(0); }
                virtual bool IsUserInSource(CSteamID, CSteamID) { return false; }
                virtual void SetInGameVoiceSpeaking(CSteamID, bool) {}
                virtual void ActivateGameOverlay(const char*) {}
                virtual void ActivateGameOverlayToUser(const char*, CSteamID) {}
                virtual void ActivateGameOverlayToWebPage(const char* pchURL, int eMode)
                {
                    Logger::Info("playtime", "steam url ActivateGameOverlayToWebPage(mode=%d) -> %s", eMode, pchURL ? pchURL : "");
                }
                virtual void ActivateGameOverlayToStore(AppId_t, int) {}
                virtual void SetPlayedWith(CSteamID) {}
                virtual void ActivateGameOverlayInviteDialog(CSteamID) {}
                virtual int GetSmallFriendAvatar(CSteamID) { return 0; }
                virtual int GetMediumFriendAvatar(CSteamID) { return 0; }
                virtual int GetLargeFriendAvatar(CSteamID) { return 0; }
                virtual bool RequestUserInformation(CSteamID, bool) { return false; }
                virtual SteamAPICall_t RequestClanOfficerList(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual CSteamID GetClanOwner(CSteamID) { return CSteamID(0); }
                virtual int GetClanOfficerCount(CSteamID) { return 0; }
                virtual CSteamID GetClanOfficerByIndex(CSteamID, int) { return CSteamID(0); }
                virtual uint32_t GetUserRestrictions() { return 0; }

                virtual bool SetRichPresence(const char* pchKey, const char* pchValue)
                {
                    if (!pchKey) return false;
                    ScopedCsLock guard(g_steam.lock);
                    if (!pchValue || pchValue[0] == '\0')
                        g_steam.richPresence.erase(pchKey);
                    else
                        g_steam.richPresence[pchKey] = pchValue;
                    return true;
                }

                virtual void ClearRichPresence()
                {
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.richPresence.clear();
                }

                virtual const char* GetFriendRichPresence(CSteamID id, const char* pchKey)
                {
                    if (id.m_steamid != g_steam.steamId || !pchKey)
                        return "";
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.richPresence.find(pchKey);
                    return it != g_steam.richPresence.end() ? it->second.c_str() : "";
                }

                virtual int GetFriendRichPresenceKeyCount(CSteamID id)
                {
                    if (id.m_steamid != g_steam.steamId)
                        return 0;
                    ScopedCsLock guard(g_steam.lock);
                    return (int)g_steam.richPresence.size();
                }

                virtual const char* GetFriendRichPresenceKeyByIndex(CSteamID id, int iKey)
                {
                    if (id.m_steamid != g_steam.steamId || iKey < 0)
                        return "";
                    ScopedCsLock guard(g_steam.lock);
                    int idx = 0;
                    for (const auto& kv : g_steam.richPresence)
                    {
                        if (idx++ == iKey)
                            return kv.first.c_str();
                    }
                    return "";
                }

                virtual void RequestFriendRichPresence(CSteamID) {}
                virtual bool InviteUserToGame(CSteamID, const char*) { return false; }
                virtual int GetCoplayFriendCount() { return 0; }
                virtual CSteamID GetCoplayFriend(int) { return CSteamID(0); }
                virtual int GetFriendCoplayTime(CSteamID) { return 0; }
                virtual AppId_t GetFriendCoplayGame(CSteamID) { return 0; }
                virtual SteamAPICall_t JoinClanChatRoom(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool LeaveClanChatRoom(CSteamID) { return false; }
                virtual int GetClanChatMemberCount(CSteamID) { return 0; }
                virtual CSteamID GetChatMemberByIndex(CSteamID, int) { return CSteamID(0); }
                virtual bool SendClanChatMessage(CSteamID, const char*) { return false; }
                virtual int GetClanChatMessage(CSteamID, int, void*, int, int*, CSteamID*) { return 0; }
                virtual bool IsClanChatAdmin(CSteamID, CSteamID) { return false; }
                virtual bool IsClanChatWindowOpenInSteam(CSteamID) { return false; }
                virtual bool OpenClanChatWindowInSteam(CSteamID) { return false; }
                virtual bool CloseClanChatWindowInSteam(CSteamID) { return false; }
                virtual bool SetListenForFriendsMessages(bool) { return true; }
                virtual bool ReplyToFriendMessage(CSteamID, const char*) { return false; }
                virtual int GetFriendMessage(CSteamID, int, void*, int, int*) { return 0; }
                virtual SteamAPICall_t GetFollowerCount(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t IsFollowing(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t EnumerateFollowingList(uint32_t) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool IsClanPublic(CSteamID) { return false; }
                virtual bool IsClanOfficialGameGroup(CSteamID) { return false; }
                virtual int GetNumChatsWithUnreadPriorityMessages() { return 0; }
                virtual void ActivateGameOverlayRemotePlayTogetherInviteDialog(CSteamID) {}
                virtual bool RegisterProtocolInOverlayBrowser(const char*) { return false; }
                virtual void ActivateGameOverlayInviteDialogConnectString(const char*) {}
            };

            // =========================================================================
            // ISteamUtils (SteamUtils010 - 34 slots, verified against Steamv151)
            // =========================================================================

            class EmulatedSteamUtils
            {
            public:
                virtual uint32_t GetSecondsSinceAppActive()
                {
                    return (uint32_t)((GetTickCount64() - g_steam.startTick) / 1000ULL);
                }
                virtual uint32_t GetSecondsSinceComputerActive() { return 0; }
                virtual int GetConnectedUniverse() { return k_EUniversePublic; }
                virtual uint32_t GetServerRealTime() { return (uint32_t)time(nullptr); }
                virtual const char* GetIPCountry() { return "US"; }
                virtual bool GetImageSize(int, uint32_t* pnWidth, uint32_t* pnHeight)
                {
                    if (pnWidth) *pnWidth = 0;
                    if (pnHeight) *pnHeight = 0;
                    return false;
                }
                virtual bool GetImageRGBA(int, uint8_t*, int) { return false; }
                virtual bool GetCSERIPPort(uint32_t*, uint16_t*) { return false; }
                virtual uint8_t GetCurrentBatteryPower() { return 255; }
                virtual uint32_t GetAppID() { return g_steam.appId; }
                virtual void SetOverlayNotificationPosition(int) {}

                virtual bool IsAPICallCompleted(SteamAPICall_t hSteamAPICall, bool* pbFailed)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.completedCalls.find(hSteamAPICall);
                    if (it == g_steam.completedCalls.end())
                    {
                        if (pbFailed) *pbFailed = false;
                        return false;
                    }
                    if (pbFailed) *pbFailed = false;
                    return true;
                }

                virtual int GetAPICallFailureReason(SteamAPICall_t) { return -1; }

                virtual bool GetAPICallResult(SteamAPICall_t hSteamAPICall, void* pCallback, int cubCallback,
                                              int iCallbackExpected, bool* pbFailed)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.completedCalls.find(hSteamAPICall);
                    if (it == g_steam.completedCalls.end())
                    {
                        if (pbFailed) *pbFailed = true;
                        return false;
                    }
                    if (iCallbackExpected != 0 && it->second.callbackId != iCallbackExpected)
                    {
                        if (pbFailed) *pbFailed = true;
                        return false;
                    }
                    if (pCallback && cubCallback > 0 && !it->second.data.empty())
                    {
                        size_t copyLen = (size_t)cubCallback < it->second.data.size()
                                             ? (size_t)cubCallback
                                             : it->second.data.size();
                        memcpy(pCallback, it->second.data.data(), copyLen);
                    }
                    if (pbFailed) *pbFailed = false;
                    return true;
                }

                virtual void RunFrame() {}
                virtual uint32_t GetIPCCallCount() { return 1; }
                virtual void SetWarningMessageHook(void*) {}
                virtual bool IsOverlayEnabled() { return false; }
                virtual bool BOverlayNeedsPresent() { return false; }
                virtual SteamAPICall_t CheckFileSignature(const char*) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool ShowGamepadTextInput(int, int, const char*, uint32_t, const char*) { return false; }
                virtual uint32_t GetEnteredGamepadTextLength() { return 0; }
                virtual bool GetEnteredGamepadTextInput(char* pchText, uint32_t cchText)
                {
                    if (pchText && cchText > 0) pchText[0] = '\0';
                    return false;
                }
                virtual const char* GetSteamUILanguage() { return "english"; }
                virtual bool IsSteamRunningInVR() { return false; }
                virtual void SetOverlayNotificationInset(int, int) {}
                virtual bool IsSteamInBigPictureMode() { return false; }
                virtual void StartVRDashboard() {}
                virtual bool IsVRHeadsetStreamingEnabled() { return false; }
                virtual void SetVRHeadsetStreamingEnabled(bool) {}
                virtual bool IsSteamChinaLauncher() { return false; }
                virtual bool InitFilterText(uint32_t) { return true; }
                virtual int FilterText(int, CSteamID, const char* pchInputMessage, char* pchOutFilteredText, uint32_t nByteSizeOutFilteredText)
                {
                    if (pchInputMessage && pchOutFilteredText && nByteSizeOutFilteredText > 0)
                    {
                        snprintf(pchOutFilteredText, nByteSizeOutFilteredText, "%s", pchInputMessage);
                        return (int)strlen(pchOutFilteredText);
                    }
                    return 0;
                }
                virtual int GetIPv6ConnectivityState(int) { return 0; }
            };

            // =========================================================================
            // ISteamApps (STEAMAPPS_INTERFACE_VERSION008 - 29 slots)
            // =========================================================================

            class EmulatedSteamApps
            {
            public:
                virtual bool BIsSubscribed() { return true; }
                virtual bool BIsLowViolence() { return false; }
                virtual bool BIsCybercafe() { return false; }
                virtual bool BIsVACBanned() { return false; }
                virtual const char* GetCurrentGameLanguage() { return "english"; }
                virtual const char* GetAvailableGameLanguages() { return "english"; }
                virtual bool BIsSubscribedApp(AppId_t) { return true; }
                virtual bool BIsDlcInstalled(AppId_t) { return true; }
                virtual uint32_t GetEarliestPurchaseUnixTime(AppId_t) { return 1670000000u; }
                virtual bool BIsSubscribedFromFreeWeekend() { return false; }
                virtual int GetDLCCount() { return 0; }
                virtual bool BGetDLCDataByIndex(int, AppId_t*, bool*, char*, int) { return false; }
                virtual void InstallDLC(AppId_t) {}
                virtual void UninstallDLC(AppId_t) {}
                virtual void RequestAppProofOfPurchaseKey(AppId_t) {}
                virtual bool GetCurrentBetaName(char* pchName, int cchNameBufferSize)
                {
                    if (pchName && cchNameBufferSize > 0) pchName[0] = '\0';
                    return false;
                }
                virtual bool MarkContentCorrupt(bool) { return false; }
                virtual uint32_t GetInstalledDepots(AppId_t, DepotId_t*, uint32_t) { return 0; }
                virtual uint32_t GetAppInstallDir(AppId_t, char* pchFolder, uint32_t cchFolderBufferSize)
                {
                    if (!pchFolder || cchFolderBufferSize == 0)
                        return 0;
                    int n = snprintf(pchFolder, cchFolderBufferSize, "%s", g_steam.installDir.c_str());
                    return n > 0 ? (uint32_t)n : 0;
                }
                virtual bool BIsAppInstalled(AppId_t) { return true; }
                virtual CSteamID GetAppOwner() { return CSteamID(g_steam.steamId); }
                virtual const char* GetLaunchQueryParam(const char*) { return ""; }
                virtual bool GetDlcDownloadProgress(AppId_t, uint64_t* punBytesDownloaded, uint64_t* punBytesTotal)
                {
                    if (punBytesDownloaded) *punBytesDownloaded = 0;
                    if (punBytesTotal) *punBytesTotal = 0;
                    return false;
                }
                virtual int GetAppBuildId() { return 1; }
                virtual void RequestAllProofOfPurchaseKeys() {}
                virtual SteamAPICall_t GetFileDetails(const char*) { return g_steam.nextApiCall.fetch_add(1); }
                virtual int GetLaunchCommandLine(char* pszCommandLine, int cubCommandLine)
                {
                    if (pszCommandLine && cubCommandLine > 0) pszCommandLine[0] = '\0';
                    return 0;
                }
                virtual bool BIsSubscribedFromFamilySharing() { return false; }
                virtual bool BIsTimedTrial(uint32_t* punSecondsAllowed, uint32_t* punSecondsPlayed)
                {
                    if (punSecondsAllowed) *punSecondsAllowed = 0;
                    if (punSecondsPlayed) *punSecondsPlayed = 0;
                    return false;
                }
            };

            // =========================================================================
            // ISteamUserStats (STEAMUSERSTATS_INTERFACE_VERSION012 - 45 slots)
            // =========================================================================

            class EmulatedSteamUserStats
            {
            public:
                virtual bool RequestCurrentStats()
                {
                    UserStatsReceived_t ev{};
                    ev.m_nGameID = g_steam.appId;
                    ev.m_eResult = k_EResultOK;
                    ev.m_steamIDUser = g_steam.steamId;
                    QueueCallback(k_iUserStatsReceived, ev);
                    return true;
                }
                virtual bool GetStatInt32(const char* pchName, int32_t* pData)
                {
                    if (!pchName || !pData) return false;
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.intStats.find(pchName);
                    *pData = it != g_steam.intStats.end() ? it->second : 0;
                    return true;
                }
                virtual bool GetStatFloat(const char* pchName, float* pData)
                {
                    if (!pchName || !pData) return false;
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.floatStats.find(pchName);
                    *pData = it != g_steam.floatStats.end() ? it->second : 0.0f;
                    return true;
                }
                virtual bool SetStatInt32(const char* pchName, int32_t nData)
                {
                    if (!pchName) return false;
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.intStats[pchName] = nData;
                    return true;
                }
                virtual bool SetStatFloat(const char* pchName, float fData)
                {
                    if (!pchName) return false;
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.floatStats[pchName] = fData;
                    return true;
                }
                virtual bool UpdateAvgRateStat(const char*, float, double) { return true; }
                virtual bool GetAchievement(const char* pchName, bool* pbAchieved)
                {
                    if (!pchName || !pbAchieved) return false;
                    ScopedCsLock guard(g_steam.lock);
                    auto it = g_steam.achievements.find(pchName);
                    *pbAchieved = it != g_steam.achievements.end() ? it->second : false;
                    return true;
                }
                virtual bool SetAchievement(const char* pchName)
                {
                    if (!pchName) return false;
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.achievements[pchName] = true;
                    return true;
                }
                virtual bool ClearAchievement(const char* pchName)
                {
                    if (!pchName) return false;
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.achievements[pchName] = false;
                    return true;
                }
                virtual bool GetAchievementAndUnlockTime(const char* pchName, bool* pbAchieved, uint32_t* punUnlockTime)
                {
                    if (punUnlockTime) *punUnlockTime = 0;
                    return GetAchievement(pchName, pbAchieved);
                }
                virtual bool StoreStats()
                {
                    UserStatsStored_t ev{};
                    ev.m_nGameID = g_steam.appId;
                    ev.m_eResult = k_EResultOK;
                    QueueCallback(k_iUserStatsStored, ev);
                    return true;
                }
                virtual int GetAchievementIcon(const char*) { return 0; }
                virtual const char* GetAchievementDisplayAttribute(const char*, const char*) { return ""; }
                virtual bool IndicateAchievementProgress(const char*, uint32_t, uint32_t) { return true; }
                virtual uint32_t GetNumAchievements() { return 0; }
                virtual const char* GetAchievementName(uint32_t) { return ""; }
                virtual SteamAPICall_t RequestUserStats(CSteamID steamIDUser)
                {
                    UserStatsReceived_t ev{};
                    ev.m_nGameID = g_steam.appId;
                    ev.m_eResult = k_EResultOK;
                    ev.m_steamIDUser = steamIDUser.m_steamid;
                    return QueueCallResult(k_iUserStatsReceived, ev);
                }
                virtual bool GetUserStatInt32(CSteamID, const char* pchName, int32_t* pData) { return GetStatInt32(pchName, pData); }
                virtual bool GetUserStatFloat(CSteamID, const char* pchName, float* pData) { return GetStatFloat(pchName, pData); }
                virtual bool GetUserAchievement(CSteamID, const char* pchName, bool* pbAchieved) { return GetAchievement(pchName, pbAchieved); }
                virtual bool GetUserAchievementAndUnlockTime(CSteamID, const char* pchName, bool* pbAchieved, uint32_t* punUnlockTime)
                {
                    return GetAchievementAndUnlockTime(pchName, pbAchieved, punUnlockTime);
                }
                virtual bool ResetAllStats(bool) { return true; }
                virtual SteamAPICall_t FindOrCreateLeaderboard(const char*, int, int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t FindLeaderboard(const char*) { return g_steam.nextApiCall.fetch_add(1); }
                virtual const char* GetLeaderboardName(uint64_t) { return ""; }
                virtual int GetLeaderboardEntryCount(uint64_t) { return 0; }
                virtual int GetLeaderboardSortMethod(uint64_t) { return 0; }
                virtual int GetLeaderboardDisplayType(uint64_t) { return 0; }
                virtual SteamAPICall_t DownloadLeaderboardEntries(uint64_t, int, int, int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t DownloadLeaderboardEntriesForUsers(uint64_t, CSteamID*, int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool GetDownloadedLeaderboardEntry(uint64_t, int, void*, int32_t*, int) { return false; }
                virtual SteamAPICall_t UploadLeaderboardScore(uint64_t, int, int32_t, const int32_t*, int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t AttachLeaderboardUGC(uint64_t, uint64_t) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t GetNumberOfCurrentPlayers()
                {
                    NumberOfCurrentPlayers_t ev{};
                    ev.m_bSuccess = 1;
                    ev.m_cPlayers = 1;
                    return QueueCallResult(k_iNumberOfCurrentPlayers, ev);
                }
                virtual SteamAPICall_t RequestGlobalAchievementPercentages() { return g_steam.nextApiCall.fetch_add(1); }
                virtual int GetMostAchievedAchievementInfo(char*, uint32_t, float*, bool*) { return -1; }
                virtual int GetNextMostAchievedAchievementInfo(int, char*, uint32_t, float*, bool*) { return -1; }
                virtual bool GetAchievementAchievedPercent(const char*, float* pflPercent)
                {
                    if (pflPercent) *pflPercent = 0.0f;
                    return false;
                }
                virtual SteamAPICall_t RequestGlobalStats(int) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool GetGlobalStatInt64(const char*, int64_t* pData) { if (pData) *pData = 0; return false; }
                virtual bool GetGlobalStatDouble(const char*, double* pData) { if (pData) *pData = 0.0; return false; }
                virtual int32_t GetGlobalStatHistoryInt64(const char*, int64_t*, uint32_t) { return 0; }
                virtual int32_t GetGlobalStatHistoryDouble(const char*, double*, uint32_t) { return 0; }
                virtual bool GetAchievementProgressLimitsInt32(const char*, int32_t*, int32_t*) { return false; }
                virtual bool GetAchievementProgressLimitsFloat(const char*, float*, float*) { return false; }
            };

            // =========================================================================
            // ISteamMatchmaking (SteamMatchMaking009 - 38 slots)
            // =========================================================================

            class EmulatedSteamMatchmaking
            {
            public:
                virtual int GetFavoriteGameCount() { return 0; }
                virtual bool GetFavoriteGame(int, AppId_t*, uint32_t*, uint16_t*, uint16_t*, uint32_t*, uint32_t*) { return false; }
                virtual int AddFavoriteGame(AppId_t, uint32_t, uint16_t, uint16_t, uint32_t, uint32_t) { return 0; }
                virtual bool RemoveFavoriteGame(AppId_t, uint32_t, uint16_t, uint16_t, uint32_t) { return false; }
                virtual SteamAPICall_t RequestLobbyList()
                {
                    LobbyMatchList_t ev{};
                    ev.m_nLobbiesMatching = 0;
                    return QueueCallResult(k_iLobbyMatchList, ev);
                }
                virtual void AddRequestLobbyListStringFilter(const char*, const char*, int) {}
                virtual void AddRequestLobbyListNumericalFilter(const char*, int, int) {}
                virtual void AddRequestLobbyListNearValueFilter(const char*, int) {}
                virtual void AddRequestLobbyListFilterSlotsAvailable(int) {}
                virtual void AddRequestLobbyListDistanceFilter(int) {}
                virtual void AddRequestLobbyListResultCountFilter(int) {}
                virtual void AddRequestLobbyListCompatibleMembersFilter(CSteamID) {}
                virtual CSteamID GetLobbyByIndex(int) { return CSteamID(0); }

                virtual SteamAPICall_t CreateLobby(int eLobbyType, int cMaxMembers)
                {
                    uint64_t lobbyId = 0x0186000000000000ULL | g_steam.nextLobbySeq.fetch_add(1);
                    {
                        ScopedCsLock guard(g_steam.lock);
                        EmulatedLobby& lob = g_steam.lobbies[lobbyId];
                        lob.id = lobbyId;
                        lob.owner = g_steam.steamId;
                        lob.lobbyType = eLobbyType;
                        lob.maxMembers = cMaxMembers > 0 ? cMaxMembers : 7;
                        lob.joinable = true;
                    }
                    LobbyCreated_t created{};
                    created.m_eResult = k_EResultOK;
                    created.m_ulSteamIDLobby = lobbyId;
                    SteamAPICall_t call = QueueCallResult(k_iLobbyCreated, created);

                    LobbyEnter_t entered{};
                    entered.m_ulSteamIDLobby = lobbyId;
                    entered.m_rgfChatPermissions = 0;
                    entered.m_bLocked = false;
                    entered.m_EChatRoomEnterResponse = 1; // k_EChatRoomEnterResponseSuccess
                    QueueCallback(k_iLobbyEnter, entered);
                    return call;
                }

                virtual SteamAPICall_t JoinLobby(CSteamID steamIDLobby)
                {
                    LobbyEnter_t entered{};
                    entered.m_ulSteamIDLobby = steamIDLobby.m_steamid;
                    entered.m_rgfChatPermissions = 0;
                    entered.m_bLocked = false;
                    entered.m_EChatRoomEnterResponse = 1;
                    return QueueCallResult(k_iLobbyEnter, entered);
                }

                virtual void LeaveLobby(CSteamID steamIDLobby)
                {
                    ScopedCsLock guard(g_steam.lock);
                    g_steam.lobbies.erase(steamIDLobby.m_steamid);
                }

                virtual bool InviteUserToLobby(CSteamID, CSteamID) { return false; }
                virtual int GetNumLobbyMembers(CSteamID steamIDLobby)
                {
                    ScopedCsLock guard(g_steam.lock);
                    return g_steam.lobbies.count(steamIDLobby.m_steamid) ? 1 : 0;
                }
                virtual CSteamID GetLobbyMemberByIndex(CSteamID steamIDLobby, int iMember)
                {
                    ScopedCsLock guard(g_steam.lock);
                    if (iMember == 0 && g_steam.lobbies.count(steamIDLobby.m_steamid))
                        return CSteamID(g_steam.steamId);
                    return CSteamID(0);
                }
                virtual const char* GetLobbyData(CSteamID steamIDLobby, const char* pchKey)
                {
                    if (!pchKey) return "";
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return "";
                    auto kit = lit->second.data.find(pchKey);
                    return kit != lit->second.data.end() ? kit->second.c_str() : "";
                }
                virtual bool SetLobbyData(CSteamID steamIDLobby, const char* pchKey, const char* pchValue)
                {
                    if (!pchKey) return false;
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    lit->second.data[pchKey] = pchValue ? pchValue : "";
                    return true;
                }
                virtual int GetLobbyDataCount(CSteamID steamIDLobby)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    return lit != g_steam.lobbies.end() ? (int)lit->second.data.size() : 0;
                }
                virtual bool GetLobbyDataByIndex(CSteamID steamIDLobby, int iLobbyData, char* pchKey, int cchKeyBufferSize,
                                                 char* pchValue, int cchValueBufferSize)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end() || iLobbyData < 0) return false;
                    int idx = 0;
                    for (const auto& kv : lit->second.data)
                    {
                        if (idx++ == iLobbyData)
                        {
                            if (pchKey && cchKeyBufferSize > 0)
                                snprintf(pchKey, (size_t)cchKeyBufferSize, "%s", kv.first.c_str());
                            if (pchValue && cchValueBufferSize > 0)
                                snprintf(pchValue, (size_t)cchValueBufferSize, "%s", kv.second.c_str());
                            return true;
                        }
                    }
                    return false;
                }
                virtual bool DeleteLobbyData(CSteamID steamIDLobby, const char* pchKey)
                {
                    if (!pchKey) return false;
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    return lit->second.data.erase(pchKey) > 0;
                }
                virtual const char* GetLobbyMemberData(CSteamID steamIDLobby, CSteamID steamIDUser, const char* pchKey)
                {
                    if (!pchKey) return "";
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return "";
                    auto mit = lit->second.memberData.find(steamIDUser.m_steamid);
                    if (mit == lit->second.memberData.end()) return "";
                    auto kit = mit->second.find(pchKey);
                    return kit != mit->second.end() ? kit->second.c_str() : "";
                }
                virtual void SetLobbyMemberData(CSteamID steamIDLobby, const char* pchKey, const char* pchValue)
                {
                    if (!pchKey) return;
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit != g_steam.lobbies.end())
                        lit->second.memberData[g_steam.steamId][pchKey] = pchValue ? pchValue : "";
                }
                virtual bool SendLobbyChatMsg(CSteamID, const void*, int) { return true; }
                virtual int GetLobbyChatEntry(CSteamID, int, CSteamID*, void*, int, int*) { return 0; }
                virtual bool RequestLobbyData(CSteamID) { return true; }
                virtual void SetLobbyGameServer(CSteamID steamIDLobby, uint32_t unGameServerIP, uint16_t unGameServerPort, CSteamID steamIDGameServer)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit != g_steam.lobbies.end())
                    {
                        lit->second.gameServerIp = unGameServerIP;
                        lit->second.gameServerPort = unGameServerPort;
                        lit->second.gameServerSteamId = steamIDGameServer.m_steamid;
                    }
                }
                virtual bool GetLobbyGameServer(CSteamID steamIDLobby, uint32_t* punGameServerIP, uint16_t* punGameServerPort, CSteamID* psteamIDGameServer)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end() || (lit->second.gameServerIp == 0 && lit->second.gameServerSteamId == 0))
                        return false;
                    if (punGameServerIP) *punGameServerIP = lit->second.gameServerIp;
                    if (punGameServerPort) *punGameServerPort = lit->second.gameServerPort;
                    if (psteamIDGameServer) *psteamIDGameServer = CSteamID(lit->second.gameServerSteamId);
                    return true;
                }
                virtual bool SetLobbyMemberLimit(CSteamID steamIDLobby, int cMaxMembers)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    lit->second.maxMembers = cMaxMembers;
                    return true;
                }
                virtual int GetLobbyMemberLimit(CSteamID steamIDLobby)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    return lit != g_steam.lobbies.end() ? lit->second.maxMembers : 0;
                }
                virtual bool SetLobbyType(CSteamID steamIDLobby, int eLobbyType)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    lit->second.lobbyType = eLobbyType;
                    return true;
                }
                virtual bool SetLobbyJoinable(CSteamID steamIDLobby, bool bLobbyJoinable)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    lit->second.joinable = bLobbyJoinable;
                    return true;
                }
                virtual CSteamID GetLobbyOwner(CSteamID steamIDLobby)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    return lit != g_steam.lobbies.end() ? CSteamID(lit->second.owner) : CSteamID(0);
                }
                virtual bool SetLobbyOwner(CSteamID steamIDLobby, CSteamID steamIDNewOwner)
                {
                    ScopedCsLock guard(g_steam.lock);
                    auto lit = g_steam.lobbies.find(steamIDLobby.m_steamid);
                    if (lit == g_steam.lobbies.end()) return false;
                    lit->second.owner = steamIDNewOwner.m_steamid;
                    return true;
                }
                virtual bool SetLinkedLobby(CSteamID, CSteamID) { return true; }
            };

            // =========================================================================
            // ISteamInventory (STEAMINVENTORY_INTERFACE_V003 - 38 slots)
            // =========================================================================

            class EmulatedSteamInventory
            {
            public:
                virtual int GetResultStatus(SteamInventoryResult_t) { return k_EResultOK; }
                virtual bool GetResultItems(SteamInventoryResult_t, void*, uint32_t* punOutItemsArraySize)
                {
                    if (punOutItemsArraySize) *punOutItemsArraySize = 0;
                    return true;
                }
                virtual bool GetResultItemProperty(SteamInventoryResult_t, uint32_t, const char*, char*, uint32_t* punValueBufferSizeOut)
                {
                    if (punValueBufferSizeOut) *punValueBufferSizeOut = 0;
                    return false;
                }
                virtual uint32_t GetResultTimestamp(SteamInventoryResult_t) { return (uint32_t)time(nullptr); }
                virtual bool CheckResultSteamID(SteamInventoryResult_t, CSteamID steamIDExpected)
                {
                    return steamIDExpected.m_steamid == g_steam.steamId;
                }
                virtual void DestroyResult(SteamInventoryResult_t) {}
                virtual bool GetAllItems(SteamInventoryResult_t* pResultHandle)
                {
                    SteamInventoryResult_t h = g_steam.nextInventoryResult.fetch_add(1);
                    if (pResultHandle) *pResultHandle = h;
                    SteamInventoryResultReady_t ev{h, k_EResultOK};
                    QueueCallback(k_iSteamInventoryResultReady, ev);
                    SteamInventoryFullUpdate_t fu{h};
                    QueueCallback(k_iSteamInventoryFullUpdate, fu);
                    return true;
                }
                virtual bool GetItemsByID(SteamInventoryResult_t* pResultHandle, const SteamItemInstanceID_t*, uint32_t)
                {
                    return GetAllItems(pResultHandle);
                }
                virtual bool SerializeResult(SteamInventoryResult_t, void*, uint32_t* punOutBufferSize)
                {
                    if (punOutBufferSize) *punOutBufferSize = 0;
                    return false;
                }
                virtual bool DeserializeResult(SteamInventoryResult_t* pOutResultHandle, const void*, uint32_t, bool)
                {
                    if (pOutResultHandle) *pOutResultHandle = -1;
                    return false;
                }
                virtual bool GenerateItems(SteamInventoryResult_t* pResultHandle, const SteamItemDef_t*, const uint32_t*, uint32_t)
                {
                    return GetAllItems(pResultHandle);
                }
                virtual bool GrantPromoItems(SteamInventoryResult_t* pResultHandle) { return GetAllItems(pResultHandle); }
                virtual bool AddPromoItem(SteamInventoryResult_t* pResultHandle, SteamItemDef_t) { return GetAllItems(pResultHandle); }
                virtual bool AddPromoItems(SteamInventoryResult_t* pResultHandle, const SteamItemDef_t*, uint32_t) { return GetAllItems(pResultHandle); }
                virtual bool ConsumeItem(SteamInventoryResult_t* pResultHandle, SteamItemInstanceID_t, uint32_t) { return GetAllItems(pResultHandle); }
                virtual bool ExchangeItems(SteamInventoryResult_t* pResultHandle, const SteamItemDef_t*, const uint32_t*, uint32_t, const SteamItemInstanceID_t*, const uint32_t*, uint32_t)
                {
                    return GetAllItems(pResultHandle);
                }
                virtual bool TransferItemQuantity(SteamInventoryResult_t* pResultHandle, SteamItemInstanceID_t, uint32_t, SteamItemInstanceID_t)
                {
                    return GetAllItems(pResultHandle);
                }
                virtual void SendItemDropHeartbeat() {}
                virtual bool TriggerItemDrop(SteamInventoryResult_t* pResultHandle, SteamItemDef_t) { return GetAllItems(pResultHandle); }
                virtual bool TradeItems(SteamInventoryResult_t* pResultHandle, CSteamID, const SteamItemInstanceID_t*, const uint32_t*, uint32_t, const SteamItemInstanceID_t*, const uint32_t*, uint32_t)
                {
                    return GetAllItems(pResultHandle);
                }
                virtual bool LoadItemDefinitions()
                {
                    SteamInventoryDefinitionUpdate_t ev{0};
                    QueueCallback(k_iSteamInventoryDefinitionUpdate, ev);
                    return true;
                }
                virtual bool GetItemDefinitionIDs(SteamItemDef_t*, uint32_t* punItemDefIDsArraySize)
                {
                    if (punItemDefIDsArraySize) *punItemDefIDsArraySize = 0;
                    return true;
                }
                virtual bool GetItemDefinitionProperty(SteamItemDef_t, const char*, char*, uint32_t* punValueBufferSizeOut)
                {
                    if (punValueBufferSizeOut) *punValueBufferSizeOut = 0;
                    return false;
                }
                virtual SteamAPICall_t RequestEligiblePromoItemDefinitionsIDs(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual bool GetEligiblePromoItemDefinitionIDs(CSteamID, SteamItemDef_t*, uint32_t* punItemDefIDsArraySize)
                {
                    if (punItemDefIDsArraySize) *punItemDefIDsArraySize = 0;
                    return true;
                }
                virtual SteamAPICall_t StartPurchase(const SteamItemDef_t*, const uint32_t*, uint32_t) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t RequestPrices() { return g_steam.nextApiCall.fetch_add(1); }
                virtual uint32_t GetNumItemsWithPrices() { return 0; }
                virtual bool GetItemsWithPrices(SteamItemDef_t*, uint64_t*, uint64_t*, uint32_t) { return false; }
                virtual bool GetItemPrice(SteamItemDef_t, uint64_t*, uint64_t*) { return false; }
                virtual uint64_t StartUpdateProperties() { return 0; }
                virtual bool RemoveProperty(uint64_t, SteamItemInstanceID_t, const char*) { return false; }
                virtual bool SetPropertyString(uint64_t, SteamItemInstanceID_t, const char*, const char*) { return false; }
                virtual bool SetPropertyBool(uint64_t, SteamItemInstanceID_t, const char*, bool) { return false; }
                virtual bool SetPropertyInt64(uint64_t, SteamItemInstanceID_t, const char*, int64_t) { return false; }
                virtual bool SetPropertyFloat(uint64_t, SteamItemInstanceID_t, const char*, float) { return false; }
                virtual bool SubmitUpdateProperties(uint64_t, SteamInventoryResult_t* pResultHandle) { return GetAllItems(pResultHandle); }
                virtual bool InspectItem(SteamInventoryResult_t* pResultHandle, const char*) { return GetAllItems(pResultHandle); }
            };

            // =========================================================================
            // ISteamGameServer (SteamGameServer013 - 44 slots)
            // =========================================================================

            class EmulatedSteamGameServer
            {
            public:
                virtual bool InitGameServer(uint32_t, uint16_t, uint16_t, uint32_t, AppId_t, const char*) { return true; }
                virtual void SetProduct(const char*) {}
                virtual void SetGameDescription(const char*) {}
                virtual void SetModDir(const char*) {}
                virtual void SetDedicatedServer(bool) {}
                virtual void LogOn(const char*)
                {
                    SteamServersConnected_t ev{0};
                    QueueCallback(k_iSteamServersConnected, ev);
                }
                virtual void LogOnAnonymous()
                {
                    SteamServersConnected_t ev{0};
                    QueueCallback(k_iSteamServersConnected, ev);
                }
                virtual void LogOff() {}
                virtual bool BLoggedOn() { return true; }
                virtual bool BSecure() { return true; }
                virtual CSteamID GetSteamID() { return CSteamID(g_steam.gameServerSteamId); }
                virtual bool WasRestartRequested() { return false; }
                virtual void SetMaxPlayerCount(int) {}
                virtual void SetBotPlayerCount(int) {}
                virtual void SetServerName(const char*) {}
                virtual void SetMapName(const char*) {}
                virtual void SetPasswordProtected(bool) {}
                virtual void SetSpectatorPort(uint16_t) {}
                virtual void SetSpectatorServerName(const char*) {}
                virtual void ClearAllKeyValues() {}
                virtual void SetKeyValue(const char*, const char*) {}
                virtual void SetGameTags(const char*) {}
                virtual void SetGameData(const char*) {}
                virtual void SetRegion(const char*) {}
                virtual bool SendUserConnectAndAuthenticate(uint32_t, const void*, uint32_t, CSteamID* pSteamIDUser)
                {
                    if (pSteamIDUser) *pSteamIDUser = CSteamID(g_steam.steamId);
                    return true;
                }
                virtual CSteamID CreateUnauthenticatedUserConnection() { return CSteamID(g_steam.steamId); }
                virtual void SendUserDisconnect(CSteamID) {}
                virtual bool BUpdateUserData(CSteamID, const char*, uint32_t) { return true; }
                virtual HAuthTicket GetAuthSessionTicket(void* pTicket, int cbMaxTicket, uint32_t* pcbTicket)
                {
                    if (pTicket && cbMaxTicket > 0) memset(pTicket, 0, (size_t)cbMaxTicket);
                    if (pcbTicket) *pcbTicket = cbMaxTicket >= 32 ? 32u : (uint32_t)(cbMaxTicket > 0 ? cbMaxTicket : 0);
                    return g_steam.nextAuthTicket.fetch_add(1);
                }
                virtual int BeginAuthSession(const void*, int, CSteamID) { return k_EBeginAuthSessionResultOK; }
                virtual void EndAuthSession(CSteamID) {}
                virtual void CancelAuthTicket(HAuthTicket) {}
                virtual int UserHasLicenseForApp(CSteamID, AppId_t) { return k_EUserHasLicenseResultHasLicense; }
                virtual bool RequestUserGroupStatus(CSteamID, CSteamID) { return true; }
                virtual void GetGameplayStats() {}
                virtual SteamAPICall_t GetServerReputation() { return g_steam.nextApiCall.fetch_add(1); }
                virtual uint32_t GetPublicIP() { return 0x7F000001u; }
                virtual bool HandleIncomingPacket(const void*, int, uint32_t, uint16_t) { return false; }
                virtual int GetNextOutgoingPacket(void*, int, uint32_t*, uint16_t*) { return 0; }
                virtual void EnableHeartbeats(bool) {}
                virtual void SetHeartbeatInterval(int) {}
                virtual void ForceHeartbeat() {}
                virtual SteamAPICall_t AssociateWithClan(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
                virtual SteamAPICall_t ComputeNewPlayerCompatibility(CSteamID) { return g_steam.nextApiCall.fetch_add(1); }
            };

            // =========================================================================
            // ISteamHTTP (STEAMHTTP_INTERFACE_VERSION003 - 25 slots, URL capture)
            // =========================================================================

            class EmulatedSteamHTTP
            {
            public:
                std::atomic<uint32_t> nextHandle{1};

                virtual uint32_t CreateHTTPRequest(int eHTTPRequestMethod, const char* pchAbsoluteURL)
                {
                    uint32_t h = nextHandle.fetch_add(1);
                    static const char* const Methods[] = {"INVALID", "GET", "HEAD", "POST", "PUT", "DELETE", "OPTIONS", "PATCH"};
                    const char* m = (eHTTPRequestMethod >= 0 && eHTTPRequestMethod < (int)std::size(Methods))
                                        ? Methods[eHTTPRequestMethod]
                                        : "UNKNOWN";
                    Logger::Info("playtime", "steam http [%u] %s %s", h, m, pchAbsoluteURL ? pchAbsoluteURL : "");
                    return h;
                }
                virtual bool SetHTTPRequestContextValue(uint32_t, uint64_t) { return true; }
                virtual bool SetHTTPRequestNetworkActivityTimeout(uint32_t, uint32_t) { return true; }
                virtual bool SetHTTPRequestHeaderValue(uint32_t hRequest, const char* pchHeaderName, const char* pchHeaderValue)
                {
                    Logger::Info("playtime", "steam http [%u] header %s: %s", hRequest,
                                 pchHeaderName ? pchHeaderName : "", pchHeaderValue ? pchHeaderValue : "");
                    return true;
                }
                virtual bool SetHTTPRequestGetOrPostParameter(uint32_t hRequest, const char* pchParamName, const char* pchParamValue)
                {
                    Logger::Info("playtime", "steam http [%u] param %s=%s", hRequest,
                                 pchParamName ? pchParamName : "", pchParamValue ? pchParamValue : "");
                    return true;
                }
                virtual bool SendHTTPRequest(uint32_t hRequest, SteamAPICall_t* pCallHandle)
                {
                    SteamAPICall_t call = g_steam.nextApiCall.fetch_add(1);
                    if (pCallHandle) *pCallHandle = call;
                    Logger::Info("playtime", "steam http [%u] SendHTTPRequest -> call=%llu", hRequest, (unsigned long long)call);
                    return true;
                }
                virtual bool SendHTTPRequestAndStreamResponse(uint32_t hRequest, SteamAPICall_t* pCallHandle)
                {
                    return SendHTTPRequest(hRequest, pCallHandle);
                }
                virtual bool DeferHTTPRequest(uint32_t) { return true; }
                virtual bool PrioritizeHTTPRequest(uint32_t) { return true; }
                virtual bool GetHTTPResponseHeaderSize(uint32_t, const char*, uint32_t* unResponseHeaderSize)
                {
                    if (unResponseHeaderSize) *unResponseHeaderSize = 0;
                    return false;
                }
                virtual bool GetHTTPResponseHeaderValue(uint32_t, const char*, uint8_t*, uint32_t) { return false; }
                virtual bool GetHTTPResponseBodySize(uint32_t, uint32_t* unBodySize)
                {
                    if (unBodySize) *unBodySize = 0;
                    return false;
                }
                virtual bool GetHTTPResponseBodyData(uint32_t, uint8_t*, uint32_t) { return false; }
                virtual bool GetHTTPStreamingResponseBodyData(uint32_t, uint32_t, uint8_t*, uint32_t) { return false; }
                virtual bool ReleaseHTTPRequest(uint32_t) { return true; }
                virtual bool GetHTTPDownloadProgressPct(uint32_t, float* pflPercentOut)
                {
                    if (pflPercentOut) *pflPercentOut = 0.0f;
                    return false;
                }
                virtual bool SetHTTPRequestRawPostBody(uint32_t, const char*, uint8_t*, uint32_t) { return true; }
                virtual uint32_t CreateCookieContainer(bool) { return 1; }
                virtual bool ReleaseCookieContainer(uint32_t) { return true; }
                virtual bool SetCookie(uint32_t, const char*, const char*, const char*) { return true; }
                virtual bool SetHTTPRequestCookieContainer(uint32_t, uint32_t) { return true; }
                virtual bool SetHTTPRequestUserAgentInfo(uint32_t, const char*) { return true; }
                virtual bool SetHTTPRequestRequiresVerifiedCertificate(uint32_t, bool) { return true; }
                virtual bool SetHTTPRequestAbsoluteTimeoutMS(uint32_t, uint32_t) { return true; }
                virtual bool GetHTTPRequestWasTimedOut(uint32_t, bool* pbWasTimedOut)
                {
                    if (pbWasTimedOut) *pbWasTimedOut = false;
                    return true;
                }
            };

            // Global instances (safe with /Zc:threadSafeInit-)
            EmulatedSteamUser g_ifaceUser;
            EmulatedSteamFriends g_ifaceFriends;
            EmulatedSteamUtils g_ifaceUtils;
            EmulatedSteamApps g_ifaceApps;
            EmulatedSteamUserStats g_ifaceUserStats;
            EmulatedSteamMatchmaking g_ifaceMatchmaking;
            EmulatedSteamInventory g_ifaceInventory;
            EmulatedSteamGameServer g_ifaceGameServer;
            EmulatedSteamHTTP g_ifaceHTTP;
            EmulatedGenericInterface g_ifaceMatchmakingServers;
            EmulatedGenericInterface g_ifaceNetworking;
            EmulatedGenericInterface g_ifaceRemoteStorage;
            EmulatedGenericInterface g_ifaceScreenshots;
            EmulatedGenericInterface g_ifaceUGC;
            EmulatedGenericInterface g_ifaceAppList;
            EmulatedGenericInterface g_ifaceMusic;
            EmulatedGenericInterface g_ifaceMusicRemote;
            EmulatedGenericInterface g_ifaceHTMLSurface;
            EmulatedGenericInterface g_ifaceController;
            EmulatedGenericInterface g_ifaceVideo;
            EmulatedGenericInterface g_ifaceParentalSettings;
            EmulatedGenericInterface g_ifaceInput;
            EmulatedGenericInterface g_ifaceParties;
            EmulatedGenericInterface g_ifaceRemotePlay;
            EmulatedGenericInterface g_ifaceGameSearch;
            EmulatedGenericInterface g_ifaceNetworkingSockets;
            EmulatedGenericInterface g_ifaceNetworkingUtils;
            EmulatedGenericInterface g_ifaceNetworkingMessages;
            EmulatedGenericInterface g_ifaceGameServerStats;

            void* ResolveInterfaceByVersion(const char* pszVersion);

            // =========================================================================
            // ISteamClient (SteamClient020 - 41 slots, verified against Steamv151)
            // =========================================================================

            class EmulatedSteamClient
            {
            public:
                virtual HSteamPipe CreateSteamPipe() { return 1; }
                virtual bool BReleaseSteamPipe(HSteamPipe) { return true; }
                virtual HSteamUser ConnectToGlobalUser(HSteamPipe) { return 1; }
                virtual HSteamUser CreateLocalUser(HSteamPipe* phSteamPipe, int)
                {
                    if (phSteamPipe) *phSteamPipe = 1;
                    return 1;
                }
                virtual void ReleaseUser(HSteamPipe, HSteamUser) {}
                virtual void* GetISteamUser(HSteamUser, HSteamPipe, const char*) { return &g_ifaceUser; }
                virtual void* GetISteamGameServer(HSteamUser, HSteamPipe, const char*) { return &g_ifaceGameServer; }
                virtual void SetLocalIPBinding(const void*, uint16_t) {}
                virtual void* GetISteamFriends(HSteamUser, HSteamPipe, const char*) { return &g_ifaceFriends; }
                virtual void* GetISteamUtils(HSteamPipe, const char*) { return &g_ifaceUtils; }
                virtual void* GetISteamMatchmaking(HSteamUser, HSteamPipe, const char*) { return &g_ifaceMatchmaking; }
                virtual void* GetISteamMatchmakingServers(HSteamUser, HSteamPipe, const char*) { return &g_ifaceMatchmakingServers; }
                virtual void* GetISteamGenericInterface(HSteamUser, HSteamPipe, const char* pchVersion) { return ResolveInterfaceByVersion(pchVersion); }
                virtual void* GetISteamUserStats(HSteamUser, HSteamPipe, const char*) { return &g_ifaceUserStats; }
                virtual void* GetISteamGameServerStats(HSteamUser, HSteamPipe, const char*) { return &g_ifaceGameServerStats; }
                virtual void* GetISteamApps(HSteamUser, HSteamPipe, const char*) { return &g_ifaceApps; }
                virtual void* GetISteamNetworking(HSteamUser, HSteamPipe, const char*) { return &g_ifaceNetworking; }
                virtual void* GetISteamRemoteStorage(HSteamUser, HSteamPipe, const char*) { return &g_ifaceRemoteStorage; }
                virtual void* GetISteamScreenshots(HSteamUser, HSteamPipe, const char*) { return &g_ifaceScreenshots; }
                virtual void* GetISteamGameSearch(HSteamUser, HSteamPipe, const char*) { return &g_ifaceGameSearch; }
                virtual void RunFrame() {}
                virtual uint32_t GetIPCCallCount() { return 1; }
                virtual void SetWarningMessageHook(void*) {}
                virtual bool BShutdownIfAllPipesClosed() { return true; }
                virtual void* GetISteamHTTP(HSteamUser, HSteamPipe, const char*) { return &g_ifaceHTTP; }
                virtual void* DEPRECATED_GetISteamUnifiedMessages(HSteamUser, HSteamPipe, const char*) { return &g_ifaceGameServerStats; }
                virtual void* GetISteamController(HSteamUser, HSteamPipe, const char*) { return &g_ifaceController; }
                virtual void* GetISteamUGC(HSteamUser, HSteamPipe, const char*) { return &g_ifaceUGC; }
                virtual void* GetISteamAppList(HSteamUser, HSteamPipe, const char*) { return &g_ifaceAppList; }
                virtual void* GetISteamMusic(HSteamUser, HSteamPipe, const char*) { return &g_ifaceMusic; }
                virtual void* GetISteamMusicRemote(HSteamUser, HSteamPipe, const char*) { return &g_ifaceMusicRemote; }
                virtual void* GetISteamHTMLSurface(HSteamUser, HSteamPipe, const char*) { return &g_ifaceHTMLSurface; }
                virtual void DEPRECATED_Set_SteamAPI_CPostAPIResultInProcess(void*) {}
                virtual void DEPRECATED_Remove_SteamAPI_CPostAPIResultInProcess(void*) {}
                virtual void Set_SteamAPI_CCheckCallbackRegisteredInProcess(void*) {}
                virtual void* GetISteamInventory(HSteamUser, HSteamPipe, const char*) { return &g_ifaceInventory; }
                virtual void* GetISteamVideo(HSteamUser, HSteamPipe, const char*) { return &g_ifaceVideo; }
                virtual void* GetISteamParentalSettings(HSteamUser, HSteamPipe, const char*) { return &g_ifaceParentalSettings; }
                virtual void* GetISteamInput(HSteamUser, HSteamPipe, const char*) { return &g_ifaceInput; }
                virtual void* GetISteamParties(HSteamUser, HSteamPipe, const char*) { return &g_ifaceParties; }
                virtual void* GetISteamRemotePlay(HSteamUser, HSteamPipe, const char*) { return &g_ifaceRemotePlay; }
            };

            EmulatedSteamClient g_ifaceClient;

            bool StartsWithNoCase(const char* str, const char* prefix)
            {
                if (!str || !prefix)
                    return false;
                return _strnicmp(str, prefix, strlen(prefix)) == 0;
            }

            void* ResolveInterfaceByVersion(const char* pszVersion)
            {
                if (!pszVersion || pszVersion[0] == '\0')
                    return &g_ifaceClient;

                if (StartsWithNoCase(pszVersion, "SteamClient")) return &g_ifaceClient;
                if (StartsWithNoCase(pszVersion, "SteamUserStats") || StartsWithNoCase(pszVersion, "STEAMUSERSTATS_INTERFACE_VERSION")) return &g_ifaceUserStats;
                if (StartsWithNoCase(pszVersion, "SteamUser")) return &g_ifaceUser;
                if (StartsWithNoCase(pszVersion, "SteamFriends")) return &g_ifaceFriends;
                if (StartsWithNoCase(pszVersion, "SteamUtils")) return &g_ifaceUtils;
                if (StartsWithNoCase(pszVersion, "SteamApps") || StartsWithNoCase(pszVersion, "STEAMAPPS_INTERFACE_VERSION")) return &g_ifaceApps;
                if (StartsWithNoCase(pszVersion, "SteamMatchMakingServers")) return &g_ifaceMatchmakingServers;
                if (StartsWithNoCase(pszVersion, "SteamMatchMaking")) return &g_ifaceMatchmaking;
                if (StartsWithNoCase(pszVersion, "SteamMatchGameSearch")) return &g_ifaceGameSearch;
                if (StartsWithNoCase(pszVersion, "SteamGameServerStats")) return &g_ifaceGameServerStats;
                if (StartsWithNoCase(pszVersion, "SteamGameServer")) return &g_ifaceGameServer;
                if (StartsWithNoCase(pszVersion, "SteamNetworkingSockets")) return &g_ifaceNetworkingSockets;
                if (StartsWithNoCase(pszVersion, "SteamNetworkingUtils")) return &g_ifaceNetworkingUtils;
                if (StartsWithNoCase(pszVersion, "SteamNetworkingMessages")) return &g_ifaceNetworkingMessages;
                if (StartsWithNoCase(pszVersion, "SteamNetworking")) return &g_ifaceNetworking;
                if (StartsWithNoCase(pszVersion, "STEAMREMOTESTORAGE_INTERFACE_VERSION")) return &g_ifaceRemoteStorage;
                if (StartsWithNoCase(pszVersion, "STEAMSCREENSHOTS_INTERFACE_VERSION")) return &g_ifaceScreenshots;
                if (StartsWithNoCase(pszVersion, "STEAMHTTP_INTERFACE_VERSION")) return &g_ifaceHTTP;
                if (StartsWithNoCase(pszVersion, "STEAMUGC_INTERFACE_VERSION")) return &g_ifaceUGC;
                if (StartsWithNoCase(pszVersion, "STEAMAPPLIST_INTERFACE_VERSION")) return &g_ifaceAppList;
                if (StartsWithNoCase(pszVersion, "STEAMMUSICREMOTE_INTERFACE_VERSION")) return &g_ifaceMusicRemote;
                if (StartsWithNoCase(pszVersion, "STEAMMUSIC_INTERFACE_VERSION")) return &g_ifaceMusic;
                if (StartsWithNoCase(pszVersion, "STEAMHTMLSURFACE_INTERFACE_VERSION")) return &g_ifaceHTMLSurface;
                if (StartsWithNoCase(pszVersion, "STEAMINVENTORY_INTERFACE_")) return &g_ifaceInventory;
                if (StartsWithNoCase(pszVersion, "STEAMVIDEO_INTERFACE_")) return &g_ifaceVideo;
                if (StartsWithNoCase(pszVersion, "STEAMPARENTALSETTINGS_INTERFACE_VERSION")) return &g_ifaceParentalSettings;
                if (StartsWithNoCase(pszVersion, "SteamInput")) return &g_ifaceInput;
                if (StartsWithNoCase(pszVersion, "SteamController")) return &g_ifaceController;
                if (StartsWithNoCase(pszVersion, "SteamParties")) return &g_ifaceParties;
                if (StartsWithNoCase(pszVersion, "STEAMREMOTEPLAY_INTERFACE_VERSION")) return &g_ifaceRemotePlay;

                Logger::Warn("playtime", "unknown Steam interface requested: %s (returning generic stub)", pszVersion);
                return &g_ifaceGameServerStats;
            }

            // =========================================================================
            // Emulated C-Export SteamAPI Functions
            // =========================================================================

            void EnsureSteamEnvironment()
            {
                const std::wstring& appId = Options::ProjectPlaytimeSteamAppId.empty()
                                                ? std::wstring(L"1961460")
                                                : Options::ProjectPlaytimeSteamAppId;

                SetEnvironmentVariableW(L"SteamAppId", appId.c_str());
                SetEnvironmentVariableW(L"SteamGameId", appId.c_str());
                SetEnvironmentVariableW(L"SteamOverlayGameId", appId.c_str());
            }

            bool __cdecl Emu_SteamAPI_RestartAppIfNecessary(uint32_t unOwnAppID)
            {
                EnsureSteamEnvironment();
                Logger::Info("playtime", "SteamAPI_RestartAppIfNecessary(%u) -> false (emulated)", unOwnAppID);
                return false;
            }

            bool __cdecl Emu_SteamAPI_Init()
            {
                EnsureSteamEnvironment();
                InitSteamEmulatorState();
                g_steam.initialized = true;
                g_steam.contextCounter++;
                Logger::Info("playtime", "SteamAPI_Init -> true (user='%s', steamId=%llu, appId=%u)",
                             g_steam.username.c_str(), (unsigned long long)g_steam.steamId, g_steam.appId);
                GameserverBridge::NotifyClientLoggedIn("steam_api");
                return true;
            }

            bool __cdecl Emu_SteamAPI_InitSafe()
            {
                return Emu_SteamAPI_Init();
            }

            void __cdecl Emu_SteamAPI_Shutdown()
            {
                g_steam.initialized = false;
                g_steam.contextCounter++;
                Logger::Info("playtime", "SteamAPI_Shutdown (emulated)");
            }

            bool __cdecl Emu_SteamAPI_IsSteamRunning()
            {
                return true;
            }

            HSteamUser __cdecl Emu_SteamAPI_GetHSteamUser()
            {
                return 1;
            }

            HSteamPipe __cdecl Emu_SteamAPI_GetHSteamPipe()
            {
                return 1;
            }

            void* __cdecl Emu_SteamClient()
            {
                return &g_ifaceClient;
            }

            const char* __cdecl Emu_SteamAPI_GetSteamInstallPath()
            {
                return g_steam.installDir.c_str();
            }

            void __cdecl Emu_SteamAPI_ReleaseCurrentThreadMemory() {}
            void __cdecl Emu_SteamAPI_SetMiniDumpComment(const char*) {}
            void __cdecl Emu_SteamAPI_WriteMiniDump(uint32_t, void*, uint32_t) {}
            void __cdecl Emu_SteamAPI_SetTryCatchCallbacks(bool) {}

            void __cdecl Emu_SteamAPI_RegisterCallback(CCallbackBase* pCallback, int iCallback)
            {
                if (!pCallback)
                    return;
                ScopedCsLock guard(g_steam.lock);
                pCallback->m_iCallback = iCallback;
                pCallback->m_nCallbackFlags |= k_ECallbackFlagsRegistered;
                if (std::find(g_steam.callbacks.begin(), g_steam.callbacks.end(), pCallback) == g_steam.callbacks.end())
                    g_steam.callbacks.push_back(pCallback);
            }

            void __cdecl Emu_SteamAPI_UnregisterCallback(CCallbackBase* pCallback)
            {
                if (!pCallback)
                    return;
                ScopedCsLock guard(g_steam.lock);
                pCallback->m_nCallbackFlags &= (uint8_t)(~k_ECallbackFlagsRegistered);
                g_steam.callbacks.erase(
                    std::remove(g_steam.callbacks.begin(), g_steam.callbacks.end(), pCallback),
                    g_steam.callbacks.end());
            }

            void __cdecl Emu_SteamAPI_RegisterCallResult(CCallbackBase* pCallback, SteamAPICall_t hAPICall)
            {
                if (!pCallback || hAPICall == 0)
                    return;
                ScopedCsLock guard(g_steam.lock);
                pCallback->m_nCallbackFlags |= k_ECallbackFlagsRegistered;
                g_steam.callResults.push_back({hAPICall, pCallback});
            }

            void __cdecl Emu_SteamAPI_UnregisterCallResult(CCallbackBase* pCallback, SteamAPICall_t hAPICall)
            {
                if (!pCallback)
                    return;
                ScopedCsLock guard(g_steam.lock);
                g_steam.callResults.erase(
                    std::remove_if(g_steam.callResults.begin(), g_steam.callResults.end(),
                                   [pCallback, hAPICall](const CallResultRegistration& r)
                                   {
                                       return r.callback == pCallback && (hAPICall == 0 || r.apiCall == hAPICall);
                                   }),
                    g_steam.callResults.end());
            }

            void __cdecl Emu_SteamAPI_RunCallbacks()
            {
                std::vector<PendingCallback> cbs;
                std::vector<PendingCallResult> results;
                {
                    ScopedCsLock guard(g_steam.lock);
                    cbs.swap(g_steam.pendingCallbacks);
                    results.swap(g_steam.pendingCallResults);
                }

                for (auto& ev : cbs)
                {
                    std::vector<CCallbackBase*> targets;
                    {
                        ScopedCsLock guard(g_steam.lock);
                        for (CCallbackBase* cb : g_steam.callbacks)
                        {
                            if (cb && cb->m_iCallback == ev.callbackId)
                                targets.push_back(cb);
                        }
                    }
                    for (CCallbackBase* cb : targets)
                        cb->Run(ev.data.data());
                }

                for (auto& res : results)
                {
                    std::vector<CCallbackBase*> targets;
                    {
                        ScopedCsLock guard(g_steam.lock);
                        for (auto it = g_steam.callResults.begin(); it != g_steam.callResults.end();)
                        {
                            if (it->apiCall == res.apiCall)
                            {
                                if (it->callback)
                                    targets.push_back(it->callback);
                                it = g_steam.callResults.erase(it);
                            }
                            else
                            {
                                ++it;
                            }
                        }
                    }
                    for (CCallbackBase* cb : targets)
                        cb->Run(res.data.data(), false, res.apiCall);
                }
            }

            void* __cdecl Emu_SteamInternal_ContextInit(void* pContextInitData)
            {
                if (!pContextInitData)
                    return nullptr;

                auto* slots = (uintptr_t*)pContextInitData;
                void* payload = (uint8_t*)pContextInitData + 0x10;

                if (slots[1] != g_steam.contextCounter)
                {
                    using InitFn = void(__cdecl*)(void*);
                    auto fn = (InitFn)slots[0];
                    if (fn)
                        fn(payload);
                    slots[1] = g_steam.contextCounter;
                }
                return payload;
            }

            void* __cdecl Emu_SteamInternal_CreateInterface(const char* pszVersion)
            {
                return ResolveInterfaceByVersion(pszVersion);
            }

            void* __cdecl Emu_SteamInternal_FindOrCreateUserInterface(HSteamUser, const char* pszVersion)
            {
                return ResolveInterfaceByVersion(pszVersion);
            }

            void* __cdecl Emu_SteamInternal_FindOrCreateGameServerInterface(HSteamUser, const char* pszVersion)
            {
                return ResolveInterfaceByVersion(pszVersion);
            }

            bool __cdecl Emu_SteamInternal_GameServer_Init(uint32_t, uint16_t, uint16_t, uint16_t, int, const char*)
            {
                InitSteamEmulatorState();
                g_steam.gameServerInitialized = true;
                g_steam.contextCounter++;
                Logger::Info("playtime", "SteamInternal_GameServer_Init -> true (emulated)");
                return true;
            }

            bool __cdecl Emu_SteamGameServer_InitSafe(uint32_t ip, uint16_t steamPort, uint16_t gamePort, uint16_t queryPort, int mode, const char* ver)
            {
                return Emu_SteamInternal_GameServer_Init(ip, steamPort, gamePort, queryPort, mode, ver);
            }

            void __cdecl Emu_SteamGameServer_Shutdown()
            {
                g_steam.gameServerInitialized = false;
                g_steam.contextCounter++;
            }

            void __cdecl Emu_SteamGameServer_RunCallbacks()
            {
                Emu_SteamAPI_RunCallbacks();
            }

            HSteamUser __cdecl Emu_SteamGameServer_GetHSteamUser() { return 1; }
            HSteamPipe __cdecl Emu_SteamGameServer_GetHSteamPipe() { return 1; }
            bool __cdecl Emu_SteamGameServer_BSecure() { return true; }
            uint64_t __cdecl Emu_SteamGameServer_GetSteamID() { return g_steam.gameServerSteamId; }
            uint32_t __cdecl Emu_SteamGameServer_GetIPCCallCount() { return 1; }

            void __cdecl Emu_SteamAPI_ManualDispatch_Init() {}
            void __cdecl Emu_SteamAPI_ManualDispatch_RunFrame(HSteamPipe) { Emu_SteamAPI_RunCallbacks(); }
            bool __cdecl Emu_SteamAPI_ManualDispatch_GetNextCallback(HSteamPipe, void*) { return false; }
            void __cdecl Emu_SteamAPI_ManualDispatch_FreeLastCallback(HSteamPipe) {}
            bool __cdecl Emu_SteamAPI_ManualDispatch_GetAPICallResult(HSteamPipe, SteamAPICall_t hCall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed)
            {
                return g_ifaceUtils.GetAPICallResult(hCall, pCallback, cubCallback, iCallbackExpected, pbFailed);
            }

            struct SteamExportHookEntry
            {
                const char* name;
                void* detour;
            };

            const SteamExportHookEntry g_steamExportHooks[] = {
                {"SteamAPI_Init", (void*)Emu_SteamAPI_Init},
                {"SteamAPI_InitSafe", (void*)Emu_SteamAPI_InitSafe},
                {"SteamAPI_Shutdown", (void*)Emu_SteamAPI_Shutdown},
                {"SteamAPI_RestartAppIfNecessary", (void*)Emu_SteamAPI_RestartAppIfNecessary},
                {"SteamAPI_IsSteamRunning", (void*)Emu_SteamAPI_IsSteamRunning},
                {"SteamAPI_RunCallbacks", (void*)Emu_SteamAPI_RunCallbacks},
                {"SteamAPI_GetHSteamUser", (void*)Emu_SteamAPI_GetHSteamUser},
                {"SteamAPI_GetHSteamPipe", (void*)Emu_SteamAPI_GetHSteamPipe},
                {"GetHSteamUser", (void*)Emu_SteamAPI_GetHSteamUser},
                {"GetHSteamPipe", (void*)Emu_SteamAPI_GetHSteamPipe},
                {"SteamClient", (void*)Emu_SteamClient},
                {"SteamAPI_GetSteamInstallPath", (void*)Emu_SteamAPI_GetSteamInstallPath},
                {"SteamAPI_ReleaseCurrentThreadMemory", (void*)Emu_SteamAPI_ReleaseCurrentThreadMemory},
                {"SteamAPI_SetMiniDumpComment", (void*)Emu_SteamAPI_SetMiniDumpComment},
                {"SteamAPI_WriteMiniDump", (void*)Emu_SteamAPI_WriteMiniDump},
                {"SteamAPI_SetTryCatchCallbacks", (void*)Emu_SteamAPI_SetTryCatchCallbacks},
                {"SteamAPI_RegisterCallback", (void*)Emu_SteamAPI_RegisterCallback},
                {"SteamAPI_UnregisterCallback", (void*)Emu_SteamAPI_UnregisterCallback},
                {"SteamAPI_RegisterCallResult", (void*)Emu_SteamAPI_RegisterCallResult},
                {"SteamAPI_UnregisterCallResult", (void*)Emu_SteamAPI_UnregisterCallResult},
                {"SteamInternal_ContextInit", (void*)Emu_SteamInternal_ContextInit},
                {"SteamInternal_CreateInterface", (void*)Emu_SteamInternal_CreateInterface},
                {"SteamInternal_FindOrCreateUserInterface", (void*)Emu_SteamInternal_FindOrCreateUserInterface},
                {"SteamInternal_FindOrCreateGameServerInterface", (void*)Emu_SteamInternal_FindOrCreateGameServerInterface},
                {"SteamInternal_GameServer_Init", (void*)Emu_SteamInternal_GameServer_Init},
                {"SteamGameServer_InitSafe", (void*)Emu_SteamGameServer_InitSafe},
                {"SteamGameServer_Shutdown", (void*)Emu_SteamGameServer_Shutdown},
                {"SteamGameServer_RunCallbacks", (void*)Emu_SteamGameServer_RunCallbacks},
                {"SteamGameServer_GetHSteamUser", (void*)Emu_SteamGameServer_GetHSteamUser},
                {"SteamGameServer_GetHSteamPipe", (void*)Emu_SteamGameServer_GetHSteamPipe},
                {"SteamGameServer_BSecure", (void*)Emu_SteamGameServer_BSecure},
                {"SteamGameServer_GetSteamID", (void*)Emu_SteamGameServer_GetSteamID},
                {"SteamGameServer_GetIPCCallCount", (void*)Emu_SteamGameServer_GetIPCCallCount},
                {"SteamAPI_ManualDispatch_Init", (void*)Emu_SteamAPI_ManualDispatch_Init},
                {"SteamAPI_ManualDispatch_RunFrame", (void*)Emu_SteamAPI_ManualDispatch_RunFrame},
                {"SteamAPI_ManualDispatch_GetNextCallback", (void*)Emu_SteamAPI_ManualDispatch_GetNextCallback},
                {"SteamAPI_ManualDispatch_FreeLastCallback", (void*)Emu_SteamAPI_ManualDispatch_FreeLastCallback},
                {"SteamAPI_ManualDispatch_GetAPICallResult", (void*)Emu_SteamAPI_ManualDispatch_GetAPICallResult},
            };

            void* FindSteamDetourByName(const char* name)
            {
                if (!name)
                    return nullptr;
                for (const auto& entry : g_steamExportHooks)
                {
                    if (strcmp(entry.name, name) == 0)
                        return entry.detour;
                }
                return nullptr;
            }

            // =========================================================================
            // Redirect / Patching Infrastructure
            // =========================================================================

            const Patchfinder::StringNeedle ProcessRequestNeedles[] = {
                Patchfinder::Wide(L"STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Wide(L"%p: request (easy handle:%p) has been added to threaded queue for processing"),
                Patchfinder::Wide(L"Could not set libcurl options for easy handle, processing HTTP request failed"),
                Patchfinder::Narrow("STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Narrow("Could not set libcurl options for easy handle, processing HTTP request failed"),
            };

            constexpr const char* ReallocPattern = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC ? 48 8B F1 41 8B D8 48 8B 0D ? ? ? ?";

            HANDLE g_verified[2] = {nullptr, nullptr};
            volatile LONG g_eosHooked = 0;
            volatile LONG g_steamHooked = 0;
            bool g_curlInstalled = false;

            // NT loader notification types for catching late-loaded EOSSDK / steam_api64 DLLs
            struct UNICODE_STRING_NT
            {
                USHORT Length;
                USHORT MaximumLength;
                PWSTR Buffer;
            };

            struct LDR_DLL_LOADED_NOTIFICATION_DATA_NT
            {
                ULONG Flags;
                const UNICODE_STRING_NT* FullDllName;
                const UNICODE_STRING_NT* BaseDllName;
                PVOID DllBase;
                ULONG SizeOfImage;
            };

            union LDR_DLL_NOTIFICATION_DATA_NT
            {
                LDR_DLL_LOADED_NOTIFICATION_DATA_NT Loaded;
            };

            constexpr ULONG LDR_DLL_NOTIFICATION_REASON_LOADED_NT = 1;

            using PLDR_DLL_NOTIFICATION_FUNCTION_NT = VOID(CALLBACK*)(
                ULONG NotificationReason,
                const LDR_DLL_NOTIFICATION_DATA_NT* NotificationData,
                PVOID Context);

            using LdrRegisterDllNotificationFn = LONG(NTAPI*)(
                ULONG Flags,
                PLDR_DLL_NOTIFICATION_FUNCTION_NT NotificationFunction,
                PVOID Context,
                PVOID* Cookie);

            PVOID g_dllNotifyCookie = nullptr;

            void EmitAbsJump(uint8_t* at, uint64_t dst)
            {
                at[0] = 0xFF;
                at[1] = 0x25;
                *(uint32_t*)(at + 2) = 0;
                *(uint64_t*)(at + 6) = dst;
            }

            // Direct 14-byte absolute jump replacement (all Steamv151 exports are >= 16-byte aligned).
            bool PatchFunctionDirect(void* targetPtr, void* detour, const char* name)
            {
                uintptr_t target = (uintptr_t)targetPtr;
                if (!target || !detour || !PE::IsExecutable(target))
                    return false;

                uint8_t patch[14];
                EmitAbsJump(patch, (uint64_t)detour);

                DWORD oldProtect = 0;
                if (!VirtualProtect((void*)target, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProtect))
                {
                    Logger::Warn("playtime", "VirtualProtect failed for %s at 0x%llx", name, (unsigned long long)target);
                    return false;
                }

                memcpy((void*)target, patch, sizeof(patch));
                FlushInstructionCache(GetCurrentProcess(), (void*)target, sizeof(patch));

                DWORD ignored = 0;
                VirtualProtect((void*)target, sizeof(patch), oldProtect, &ignored);
                return true;
            }

            // Patch delay-import IAT entries for steam_api64.dll directly in the game EXE
            // so SteamAPI calls route to our emulator even without Steam running.
            int PatchExeSteamDelayImports(uint64_t moduleBase)
            {
                if (!moduleBase)
                    return 0;

                auto* dos = (const IMAGE_DOS_HEADER*)moduleBase;
                if (dos->e_magic != IMAGE_DOS_SIGNATURE)
                    return 0;

                auto* nt = (const IMAGE_NT_HEADERS64*)(moduleBase + dos->e_lfanew);
                if (nt->Signature != IMAGE_NT_SIGNATURE)
                    return 0;

                const IMAGE_DATA_DIRECTORY& delayDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
                if (!delayDir.VirtualAddress || !delayDir.Size)
                    return 0;

                int patched = 0;
                auto* desc = (const IMAGE_DELAYLOAD_DESCRIPTOR*)(moduleBase + delayDir.VirtualAddress);
                for (; desc->DllNameRVA != 0; ++desc)
                {
                    const char* dllName = (const char*)(moduleBase + desc->DllNameRVA);
                    if (!dllName || (_stricmp(dllName, "steam_api64.dll") != 0 &&
                                     _stricmp(dllName, "steamapi.dll") != 0 &&
                                     _stricmp(dllName, "steam_api.dll") != 0))
                        continue;

                    if (!desc->ImportNameTableRVA || !desc->ImportAddressTableRVA)
                        continue;

                    auto* nameThunk = (const IMAGE_THUNK_DATA64*)(moduleBase + desc->ImportNameTableRVA);
                    auto* iatThunk = (IMAGE_THUNK_DATA64*)(moduleBase + desc->ImportAddressTableRVA);

                    for (; nameThunk->u1.AddressOfData != 0; ++nameThunk, ++iatThunk)
                    {
                        if (IMAGE_SNAP_BY_ORDINAL64(nameThunk->u1.Ordinal))
                            continue;

                        auto* ibn = (const IMAGE_IMPORT_BY_NAME*)(moduleBase + nameThunk->u1.AddressOfData);
                        void* detour = FindSteamDetourByName((const char*)ibn->Name);
                        if (!detour)
                            continue;

                        DWORD oldProtect = 0;
                        if (VirtualProtect(&iatThunk->u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &oldProtect))
                        {
                            iatThunk->u1.Function = (ULONGLONG)detour;
                            DWORD ignored = 0;
                            VirtualProtect(&iatThunk->u1.Function, sizeof(ULONGLONG), oldProtect, &ignored);
                            patched++;
                        }
                    }
                }

                if (patched > 0)
                    Logger::Info("playtime", "patched %d steam_api64.dll delay-import IAT entries in main exe", patched);
                return patched;
            }

            HMODULE FindOrLoadSteamModule()
            {
                static const wchar_t* const Names[] = {
                    L"steam_api64.dll",
                    L"steamapi.dll",
                    L"steam_api.dll",
                };

                for (const wchar_t* name : Names)
                {
                    if (HMODULE mod = GetModuleHandleW(name))
                        return mod;
                }

                if (!Options::ProjectPlaytimeAutoLoadSteam)
                    return nullptr;

                std::wstring exeDir = ExecutableDirectory();
                std::wstring dllDir = Options::Directory();

                const std::wstring candidates[] = {
                    exeDir + L"steam_api64.dll",
                    exeDir + L"steamapi.dll",
                    dllDir + L"steam_api64.dll",
                    dllDir + L"steamapi.dll",
                };

                for (const std::wstring& path : candidates)
                {
                    if (FileExistsW(path))
                    {
                        if (HMODULE mod = LoadLibraryW(path.c_str()))
                        {
                            Logger::Info("playtime", "loaded steam api from %ls", path.c_str());
                            return mod;
                        }
                    }
                }

                if (!exeDir.empty())
                {
                    std::wstring steamworksRoot = exeDir + L"..\\..\\..\\Engine\\Binaries\\ThirdParty\\Steamworks\\";
                    WIN32_FIND_DATAW fd{};
                    HANDLE find = FindFirstFileW((steamworksRoot + L"Steamv*").c_str(), &fd);
                    if (find != INVALID_HANDLE_VALUE)
                    {
                        do
                        {
                            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                            {
                                std::wstring dllPath = steamworksRoot + fd.cFileName + L"\\Win64\\steam_api64.dll";
                                if (FileExistsW(dllPath))
                                {
                                    FindClose(find);
                                    if (HMODULE mod = LoadLibraryW(dllPath.c_str()))
                                    {
                                        Logger::Info("playtime", "loaded steam api from UE4 Steamworks dir: %ls", dllPath.c_str());
                                        return mod;
                                    }
                                    return nullptr;
                                }
                            }
                        } while (FindNextFileW(find, &fd));
                        FindClose(find);
                    }
                }

                for (const wchar_t* name : Names)
                {
                    if (HMODULE mod = LoadLibraryW(name))
                    {
                        Logger::Info("playtime", "loaded %ls via search path", name);
                        return mod;
                    }
                }

                return nullptr;
            }

            void HookSteamModule(HMODULE steamMod)
            {
                if (!steamMod)
                    return;

                if (InterlockedCompareExchange(&g_steamHooked, 1, 0) != 0)
                    return;

                SetStage("playtime:hook steam");
                EnsureSteamEnvironment();
                InitSteamEmulatorState();

                wchar_t modPath[MAX_PATH]{};
                GetModuleFileNameW(steamMod, modPath, MAX_PATH);
                Logger::Info("playtime", "replacing steam module %ls (0x%llx) with emulator (user='%s', steamId=%llu)",
                             modPath, (unsigned long long)steamMod, g_steam.username.c_str(), (unsigned long long)g_steam.steamId);

                int curlHooked = CurlFallback::HookModule((uint64_t)steamMod, CurlFallback::ModuleSteam, "steam");
                if (curlHooked > 0)
                    Logger::Info("playtime", "steam module curl_easy_setopt hooked (%d)", curlHooked);

                int hookedCount = 0;
                for (const auto& entry : g_steamExportHooks)
                {
                    void* fn = (void*)GetProcAddress(steamMod, entry.name);
                    if (fn && PatchFunctionDirect(fn, entry.detour, entry.name))
                        hookedCount++;
                }

                Logger::Info("playtime", "emulated %d/%zu steam_api64.dll exports",
                             hookedCount, std::size(g_steamExportHooks));
            }

            HMODULE FindOrLoadEosModule()
            {
                if (HMODULE mod = GetModuleHandleW(L"EOSSDK-Win64-Shipping.dll"))
                    return mod;
                if (HMODULE mod = LoadLibraryW(L"EOSSDK-Win64-Shipping.dll"))
                    return mod;

                std::wstring exeDir = ExecutableDirectory();
                if (!exeDir.empty())
                {
                    const std::wstring candidates[] = {
                        exeDir + L"EOSSDK-Win64-Shipping.dll",
                        exeDir + L"..\\..\\..\\Engine\\Binaries\\ThirdParty\\EOSSDK\\Win64\\EOSSDK-Win64-Shipping.dll",
                        exeDir + L"..\\..\\..\\Engine\\Binaries\\ThirdParty\\EOSSDK\\SDK\\Bin\\EOSSDK-Win64-Shipping.dll",
                    };
                    for (const std::wstring& path : candidates)
                    {
                        if (FileExistsW(path))
                        {
                            if (HMODULE mod = LoadLibraryW(path.c_str()))
                            {
                                Logger::Info("playtime", "loaded EOSSDK from %ls", path.c_str());
                                return mod;
                            }
                        }
                    }
                }
                return nullptr;
            }

            uint64_t FindProcessRequestRef(uint64_t module)
            {
                return Patchfinder::FindFirstStringRef(ProcessRequestNeedles, std::size(ProcessRequestNeedles), module);
            }

            uint64_t FindFunctionStartHeuristic(uint64_t processRequestStr, bool isEos)
            {
                uint8_t sig1[] = {0x4c, 0x8b, 0xdc};
                uint8_t sig2[] = {0x48, 0x8b, 0xc4};
                uint8_t sig3[] = {0x48, 0x81, 0xec};
                uint8_t sig4[] = {0x48, 0x83, 0xec};
                uint8_t sig5[] = {0x40};
                uint8_t sig6[] = {0x48, 0x89, 0x5c};

                for (int i = 0; i < 2048; i++)
                {
                    if (isEos)
                    {
                        if (Patchfinder::CheckBytes(processRequestStr, i, sig6, 3, true))
                            return processRequestStr - i;
                        continue;
                    }

                    if (Patchfinder::CheckBytes(processRequestStr, i, sig1, 3, true) ||
                        Patchfinder::CheckBytes(processRequestStr, i, sig2, 3, true))
                        return processRequestStr - i;

                    if (Patchfinder::CheckBytes(processRequestStr, i, sig3, 3, true) ||
                        Patchfinder::CheckBytes(processRequestStr, i, sig4, 3, true))
                    {
                        for (int x = 0; x < 50; x++)
                        {
                            if (Patchfinder::CheckBytes(processRequestStr, i + x, sig5, 1, true))
                                return processRequestStr - i - x;
                            if (Patchfinder::CheckBytes(processRequestStr, i + x, sig1, 3, true) ||
                                Patchfinder::CheckBytes(processRequestStr, i + x, sig2, 3, true) ||
                                Patchfinder::CheckBytes(processRequestStr, i + x, sig6, 3, true))
                                break;
                        }
                    }
                }

                return 0;
            }

            bool PatchVtableSlot(uint64_t slot, void* hook, void** original, uint64_t processRequest)
            {
                __try
                {
                    DWORD oldProtect;
                    if (!VirtualProtect((void*)slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
                        return false;

                    if (original)
                        *original = (void*)processRequest;
                    *(void**)slot = hook;

                    VirtualProtect((void*)slot, sizeof(void*), oldProtect, &oldProtect);
                    return true;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            bool InitializeForModule(uint64_t module, void* hook, void** original, bool isEos, bool* foundButNoVtable,
                                     uint64_t knownRef = 0)
            {
                const char* moduleName = isEos ? "eossdk" : "playtime_multiplayer";
                SetStage("playtime:find processrequest");

                uint64_t processRequestStr = knownRef ? knownRef : FindProcessRequestRef(module);
                if (!processRequestStr)
                {
                    Logger::Warn("playtime", "%s failed to find processrequest string ref", moduleName);
                    return false;
                }

                uint64_t processRequest = Patchfinder::FindFunctionStart(processRequestStr, module);
                if (processRequest)
                    Logger::Info("playtime", "%s processrequest at 0x%llx (pdata)", moduleName, (unsigned long long)processRequest);
                else
                    processRequest = FindFunctionStartHeuristic(processRequestStr, isEos);

                if (!processRequest)
                {
                    Logger::Warn("playtime", "%s failed to locate processrequest prologue", moduleName);
                    return false;
                }

                auto text = PE::Text(module);
                if (text && (processRequest < (uint64_t)text.begin || processRequest >= (uint64_t)text.begin + text.size))
                {
                    Logger::Warn("playtime", "%s processrequest outside text section, false positive", moduleName);
                    return false;
                }

                uint64_t processRequestVft = Patchfinder::FindPointerInRData(processRequest, module);
                if (!processRequestVft)
                {
                    if (foundButNoVtable)
                        *foundButNoVtable = true;
                    Logger::Warn("playtime", "%s vtable entry not found for processrequest", moduleName);
                    return false;
                }

                if (!PatchVtableSlot(processRequestVft, hook, original, processRequest))
                {
                    Logger::Error("playtime", "%s exception patching vtable", moduleName);
                    return false;
                }

                Logger::Info("playtime", "%s processrequest vtable hook installed (slot 0x%llx)", moduleName,
                             (unsigned long long)processRequestVft);
                return true;
            }

            bool ProcessRequestHook(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                    self->RedirectRequest(false);

                SetStage("playtime:processrequest original");
                return Unreal::FCurlHttpRequest::ProcessRequestOG(self);
            }

            bool ProcessRequestHookEos(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                    self->RedirectRequest(true);

                SetStage("playtime:processrequest original eos");
                return Unreal::FCurlHttpRequest::ProcessRequestOG__EOS(self);
            }

            bool HookEosModule(HMODULE eosMod)
            {
                if (!eosMod)
                    return false;

                if (InterlockedCompareExchange(&g_eosHooked, 1, 0) != 0)
                    return true;

                SetStage("playtime:hook eos");
                if (Options::Mode == RedirectMode::Dumper)
                {
                    CurlFallback::HookModule((uint64_t)eosMod, CurlFallback::ModuleEos, "eos");
                    return true;
                }

                int curlCount = CurlFallback::HookModule((uint64_t)eosMod, CurlFallback::ModuleEos, "eos");
                if (curlCount > 0)
                    g_curlInstalled = true;

                bool vtableOk = InitializeForModule((uint64_t)eosMod, (void*)ProcessRequestHookEos,
                                                    (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG__EOS, true, nullptr);

                if (vtableOk && curlCount > 0 && !Redirection::BackendUsesTls())
                    CurlFallback::Uninstall(CurlFallback::ModuleEos);

                return vtableOk || curlCount > 0;
            }

            DWORD WINAPI LateHookWorker(LPVOID param)
            {
                HMODULE mod = (HMODULE)param;
                if (!mod)
                    return 0;

                wchar_t name[MAX_PATH]{};
                if (!GetModuleFileNameW(mod, name, MAX_PATH))
                    return 0;

                const wchar_t* base = wcsrchr(name, L'\\');
                base = base ? base + 1 : name;

                if (_wcsicmp(base, L"EOSSDK-Win64-Shipping.dll") == 0)
                {
                    Logger::Info("playtime", "detected late load of %ls", base);
                    HookEosModule(mod);
                }
                else if (_wcsicmp(base, L"steam_api64.dll") == 0 ||
                         _wcsicmp(base, L"steamapi.dll") == 0 ||
                         _wcsicmp(base, L"steam_api.dll") == 0)
                {
                    Logger::Info("playtime", "detected late load of %ls", base);
                    HookSteamModule(mod);
                }
                return 0;
            }

            VOID CALLBACK OnDllNotification(ULONG reason, const LDR_DLL_NOTIFICATION_DATA_NT* data, PVOID)
            {
                if (reason != LDR_DLL_NOTIFICATION_REASON_LOADED_NT || !data || !data->Loaded.BaseDllName || !data->Loaded.BaseDllName->Buffer)
                    return;

                std::wstring_view baseName(data->Loaded.BaseDllName->Buffer, data->Loaded.BaseDllName->Length / sizeof(wchar_t));
                bool isEos = baseName.size() == 25 && _wcsnicmp(baseName.data(), L"EOSSDK-Win64-Shipping.dll", 25) == 0;
                bool isSteam = (baseName.size() == 15 && _wcsnicmp(baseName.data(), L"steam_api64.dll", 15) == 0) ||
                               (baseName.size() == 12 && _wcsnicmp(baseName.data(), L"steamapi.dll", 12) == 0) ||
                               (baseName.size() == 13 && _wcsnicmp(baseName.data(), L"steam_api.dll", 13) == 0);

                if ((isEos && !g_eosHooked) || (isSteam && !g_steamHooked))
                {
                    HANDLE t = CreateThread(nullptr, 0, LateHookWorker, data->Loaded.DllBase, 0, nullptr);
                    if (t)
                        CloseHandle(t);
                }
            }

            void RegisterDllWatcher()
            {
                HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
                if (!ntdll)
                    return;

                auto registerFn = (LdrRegisterDllNotificationFn)GetProcAddress(ntdll, "LdrRegisterDllNotification");
                if (!registerFn)
                    return;

                if (registerFn(0, OnDllNotification, nullptr, &g_dllNotifyCookie) == 0)
                    Logger::Info("playtime", "dll load watcher registered for EOSSDK and steam_api64");
            }
        }

        void NotifyRedirectVerified(bool isEos)
        {
            HANDLE event = g_verified[isEos ? 1 : 0];
            if (event)
                SetEvent(event);

            if (g_curlInstalled && !Redirection::BackendUsesTls())
                CurlFallback::Uninstall(isEos ? CurlFallback::ModuleEos : CurlFallback::ModuleGame);
        }

        void Init()
        {
            SetStage("playtime:init");

            Unreal::backend.String = Options::BackendUrl.data();
            Unreal::backend.Length = (uint32_t)Options::BackendUrl.size() + 1;
            Unreal::backend.MaxSize = (uint32_t)Options::BackendUrl.size() + 1;

            Redirection::Prepare();
            InitSteamEmulatorState();

            g_verified[0] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_verified[1] = CreateEventW(nullptr, TRUE, FALSE, nullptr);

            Logger::Info("playtime", "project playtime redirect engine starting (steamAppId=%u, user='%s', steamId=%llu)",
                         g_steam.appId, g_steam.username.c_str(), (unsigned long long)g_steam.steamId);

            EnsureSteamEnvironment();
            RegisterDllWatcher();

            const uint64_t gameModule = PE::ImageBase;
            if (!gameModule)
            {
                Logger::Error("playtime", "main module base unknown, nothing to hook");
                return;
            }

            // Patch delay-import IAT in main EXE first so no SteamAPI call can ever launch Steam.
            PatchExeSteamDelayImports(gameModule);

            HMODULE steamModule = FindOrLoadSteamModule();
            if (steamModule)
                HookSteamModule(steamModule);
            else
                Logger::Warn("playtime", "steam_api64.dll / steamapi.dll not found yet; delay-import IAT patched and watcher active");

            HMODULE eosModule = FindOrLoadEosModule();

            if (Options::Mode == RedirectMode::Dumper)
            {
                Dumper::Init("projectplaytime");
                SetStage("playtime:dumper curl");
                bool ok = CurlFallback::Install(gameModule, eosModule);
                if (eosModule)
                    InterlockedExchange(&g_eosHooked, 1);
                if (ok)
                    Logger::Info("playtime", "project playtime dumper mode ready (no redirection, capturing requests and responses)");
                else
                    Logger::Error("playtime", "project playtime dumper mode failed to hook curl_easy_setopt");
                SetStage("playtime:ready");
                return;
            }

            Patchfinder::Pattern reallocPattern(ReallocPattern);
            Unreal::FMemory__Realloc = reallocPattern.Scan(gameModule, false);
            if (Unreal::FMemory__Realloc)
                Logger::Info("playtime", "fmemory realloc found at 0x%llx", (unsigned long long)Unreal::FMemory__Realloc);
            else
                Logger::Warn("playtime", "fmemory realloc not found yet, redirect still works");

            SetStage("playtime:curl fallback");
            g_curlInstalled = CurlFallback::Install(gameModule, nullptr);

            bool eosHooked = false;
            if (eosModule)
                eosHooked = HookEosModule(eosModule);
            else
                Logger::Warn("playtime", "EOSSDK-Win64-Shipping.dll not found yet; watcher will hook on load");

            bool gameHooked = false;
            bool permanentFail = false;

            const ULONGLONG deadline = GetTickCount64() + 4000;
            for (;;)
            {
                uint64_t ref = FindProcessRequestRef(gameModule);
                if (ref)
                {
                    bool foundButNoVtable = false;
                    gameHooked = InitializeForModule(gameModule, (void*)ProcessRequestHook,
                                                     (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG, false,
                                                     &foundButNoVtable, ref);
                    if (foundButNoVtable)
                    {
                        Logger::Warn("playtime", "processrequest found but no vtable match, keeping curl fallback");
                        permanentFail = true;
                    }
                    if (gameHooked || permanentFail)
                        break;
                }

                if (GetTickCount64() >= deadline)
                    break;
                Sleep(20);
            }

            if (gameHooked)
            {
                if (!Unreal::FMemory__Realloc)
                {
                    Patchfinder::Pattern reallocRetry(ReallocPattern);
                    for (int r = 0; r < 40 && !Unreal::FMemory__Realloc; r++)
                    {
                        Unreal::FMemory__Realloc = reallocRetry.Scan(gameModule, false);
                        if (!Unreal::FMemory__Realloc)
                            Sleep(25);
                    }
                }

                if (g_curlInstalled && !Redirection::BackendUsesTls())
                    CurlFallback::Uninstall(CurlFallback::ModuleGame);

                Logger::Info("playtime", "project playtime redirect engine ready (game=%s, eos=%s, steam=%s)",
                             "vtable", eosHooked ? "hooked" : "watching", g_steamHooked ? "emulated" : "iat-emulated");
            }
            else if (g_curlInstalled)
            {
                Logger::Info("playtime", "project playtime redirect engine ready (curl fallback active, eos=%s, steam=%s)",
                             eosHooked ? "hooked" : "watching", g_steamHooked ? "emulated" : "iat-emulated");
            }
            else
            {
                Logger::Error("playtime", "all redirect strategies failed for main exe (eos=%s, steam=%s)",
                              eosHooked ? "hooked" : "watching", g_steamHooked ? "emulated" : "iat-emulated");
            }

            SetStage("playtime:ready");
        }
    }
}

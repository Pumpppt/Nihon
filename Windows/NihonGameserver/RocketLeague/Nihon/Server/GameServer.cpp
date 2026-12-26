#include "GameServer.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"
#include "../UE3/UE3Engine.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

namespace NihonGS {

static std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), out.data(), len);
    return out;
}

void GameServer::Start(HMODULE selfModule) {
    if (s_Running.exchange(true)) {
        return;
    }
    s_SelfModule = selfModule;
    s_Thread = CreateThread(nullptr, 0, &GameServer::WorkerThread, nullptr, 0, nullptr);
}

void GameServer::Stop() {
    s_Running.store(false);
    RemoveViewportHook();
    if (s_Thread) {
        WaitForSingleObject(s_Thread, 2000);
        CloseHandle(s_Thread);
        s_Thread = nullptr;
    }
}

static void PatchNetworkEncryptionChecks() {
    static bool s_Patched = false;
    if (s_Patched) return;
    s_Patched = true;

    const uintptr_t base = Memory::MainModuleBase();
    const auto text = Memory::GetSection(base, ".text");
    if (!text.Base || text.Size < 32) return;

    int patchedCount = 0;
    const uintptr_t textBase = reinterpret_cast<uintptr_t>(text.Base);
    const auto* bytes = text.Base;
    for (size_t i = 0; i + 28 < text.Size; ++i) {
        if (bytes[i] == 0x48 && bytes[i + 1] == 0x8D && bytes[i + 2] == 0x15 &&
            bytes[i + 7] == 0x48 && bytes[i + 8] == 0x8B && bytes[i + 9] == 0xCE &&
            bytes[i + 10] == 0xE8 &&
            bytes[i + 15] == 0x85 && bytes[i + 16] == 0xC0 &&
            bytes[i + 17] == 0x75 &&
            bytes[i + 19] == 0xC7 && bytes[i + 20] == 0x87 &&
            bytes[i + 21] == 0x4C && bytes[i + 22] == 0x02 &&
            bytes[i + 23] == 0x00 && bytes[i + 24] == 0x00 &&
            bytes[i + 25] == 0x01 && bytes[i + 26] == 0x00 &&
            bytes[i + 27] == 0x00 && bytes[i + 28] == 0x00) {
            uint8_t* jneAddr = reinterpret_cast<uint8_t*>(textBase + i + 17);
            DWORD oldProt = 0;
            if (VirtualProtect(jneAddr, 1, PAGE_EXECUTE_READWRITE, &oldProt)) {
                *jneAddr = 0xEB;
                DWORD tmp = 0;
                VirtualProtect(jneAddr, 1, oldProt, &tmp);
                FlushInstructionCache(GetCurrentProcess(), jneAddr, 1);
                ++patchedCount;
                Logger::Info("Patched network encryption check #%d at RVA 0x%llX",
                             patchedCount, static_cast<unsigned long long>((textBase + i + 17) - base));
            }
        }
    }
    if (patchedCount == 0) {
        Logger::Warn("Network encryption check pattern not found");
    }
}

static std::string ReadFStringAscii(const UE3::FString& fs) {
    if (!fs.Data || fs.Count <= 1 || fs.Count > 512) return {};
    const uintptr_t addr = reinterpret_cast<uintptr_t>(fs.Data);
    if (addr < 0x10000ULL || addr >= 0x7FFFFFFFFFFFULL) return {};
    std::string out;
    out.reserve(static_cast<size_t>(fs.Count - 1));
    for (int32_t i = 0; i < fs.Count - 1 && fs.Data[i] != L'\0'; ++i) {
        wchar_t ch = fs.Data[i];
        out.push_back((ch >= 32 && ch < 127) ? static_cast<char>(ch) : ' ');
    }
    return out;
}

static std::string FormatDisplayLabel(std::string s) {
    if (s.size() > 2 && (s.compare(s.size() - 2, 2, "_P") == 0 || s.compare(s.size() - 2, 2, "_p") == 0)) {
        s.erase(s.size() - 2);
    }
    for (char& c : s) {
        if (c == '_') c = ' ';
    }
    return s;
}

void GameServer::DiscoverCatalog() {
    if (s_Catalog.Loaded) return;

    {
        wchar_t exePath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::filesystem::path cookedDir = std::filesystem::path(exePath).parent_path() / L".." / L".." / L"TAGame" / L"CookedPCConsole";
            std::error_code ec;
            if (std::filesystem::exists(cookedDir, ec)) {
                std::vector<ArenaInfo> arenas;
                for (const auto& entry : std::filesystem::directory_iterator(cookedDir, ec)) {
                    if (!entry.is_regular_file()) continue;
                    std::string stem = entry.path().stem().string();
                    std::string ext = entry.path().extension().string();
                    std::string extLower = ext;
                    std::transform(extLower.begin(), extLower.end(), extLower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
                    if (extLower != ".upk") continue;
                    if (stem.size() < 3) continue;
                    char last = (char)std::tolower((unsigned char)stem.back());
                    if (last != 'p' || stem[stem.size() - 2] != '_') continue;

                    std::string stemLower = stem;
                    std::transform(stemLower.begin(), stemLower.end(), stemLower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
                    if (stemLower.rfind("menu_", 0) == 0 || stemLower.rfind("startup", 0) == 0 ||
                        stemLower.rfind("test", 0) == 0 || stemLower.rfind("audio", 0) == 0 ||
                        stemLower.rfind("sfx", 0) == 0 || stemLower.rfind("intro", 0) == 0 ||
                        stemLower.rfind("tutorial", 0) == 0 || stemLower.rfind("garage", 0) == 0 ||
                        stemLower.rfind("mainmenu", 0) == 0) {
                        continue;
                    }
                    arenas.push_back({ FormatDisplayLabel(stem), stem });
                }
                std::sort(arenas.begin(), arenas.end(), [](const ArenaInfo& a, const ArenaInfo& b) {
                    return a.DisplayName < b.DisplayName;
                });

                for (size_t i = 0; i < arenas.size(); ++i) {
                    if (_stricmp(arenas[i].MapName.c_str(), "Park_P") == 0) {
                        s_Settings.ArenaIndex = static_cast<int>(i);
                        break;
                    }
                }
                s_Catalog.Arenas = std::move(arenas);
            }
        }
    }

    {
        auto rawPlaylists = UE3::Engine::FindAllLiveInstancesOfClass("GameSettingPlaylist_X");
        std::map<int, PlaylistInfo> byId;
        for (UE3::UObject* pl : rawPlaylists) {
            if (!pl || !pl->Class) continue;
            const auto* bytes = reinterpret_cast<const uint8_t*>(pl);

            const int32_t idOff = UE3::Engine::FindPropertyOffset(pl->Class, "PlaylistId");
            if (idOff < 0) continue;
            const int32_t plId = *reinterpret_cast<const int32_t*>(bytes + idOff);
            if (plId <= 0) continue;

            PlaylistInfo info{};
            info.PlaylistId = plId;

            const int32_t titleOff = UE3::Engine::FindPropertyOffset(pl->Class, "Title");
            if (titleOff >= 0) {
                info.DisplayName = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(bytes + titleOff));
            }
            if (info.DisplayName.empty()) {
                info.DisplayName = FormatDisplayLabel(UE3::Engine::GetObjectName(pl));
            }

            const int32_t descOff = UE3::Engine::FindPropertyOffset(pl->Class, "Description");
            if (descOff >= 0) {
                info.Description = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(bytes + descOff));
            }

            const int32_t pcOff = UE3::Engine::FindPropertyOffset(pl->Class, "PlayerCount");
            if (pcOff >= 0) {
                int32_t pc = *reinterpret_cast<const int32_t*>(bytes + pcOff);
                if (pc >= 2 && pc <= 16) info.PlayerCount = pc;
            }

            const int32_t stdOff = UE3::Engine::FindPropertyOffset(pl->Class, "bStandard");
            if (stdOff >= 0) {
                uint32_t flags = *reinterpret_cast<const uint32_t*>(bytes + stdOff);
                info.IsRanked = (flags & 0x2u) != 0;
            }

            const int32_t cmdOff = UE3::Engine::FindPropertyOffset(pl->Class, "ServerCommand");
            if (cmdOff >= 0) {
                info.ServerCommand = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(bytes + cmdOff));
            }

            info.GameClass = "TAGame.GameInfo_Soccar_TA";
            const size_t gpos = info.ServerCommand.find("Game=");
            if (gpos != std::string::npos) {
                size_t end = info.ServerCommand.find_first_of("? ", gpos + 5);
                std::string cls = info.ServerCommand.substr(gpos + 5, (end == std::string::npos) ? std::string::npos : (end - (gpos + 5)));
                if (!cls.empty()) info.GameClass = cls;
            }

            const int32_t mapOff = UE3::Engine::FindPropertyOffset(pl->Class, "MapName");
            if (mapOff >= 0) {
                std::string mn = UE3::Engine::GetNameString(*reinterpret_cast<const UE3::FName*>(bytes + mapOff));
                if (!mn.empty() && mn != "None") info.DefaultMap = mn;
            }

            byId[plId] = std::move(info);
        }

        s_Catalog.Playlists.clear();
        for (auto& kv : byId) {
            s_Catalog.Playlists.push_back(std::move(kv.second));
        }
        for (size_t i = 0; i < s_Catalog.Playlists.size(); ++i) {
            if (s_Catalog.Playlists[i].PlaylistId == 2) {
                s_Settings.PlaylistIndex = static_cast<int>(i);
                s_Settings.TeamSize = (std::max)(1, s_Catalog.Playlists[i].PlayerCount / 2);
                s_Settings.Ranked = s_Catalog.Playlists[i].IsRanked;
                break;
            }
        }
    }

    {
        auto rawMutators = UE3::Engine::FindAllLiveInstancesOfClass("MutatorGameSetting_TA");
        std::map<std::string, std::vector<MutatorOption>> grouped;
        std::set<std::string> seenTags;
        for (UE3::UObject* m : rawMutators) {
            if (!m) continue;
            std::string tag = UE3::Engine::GetObjectName(m);
            if (tag.empty() || tag.rfind("Default__", 0) == 0) continue;
            if (!seenTags.insert(tag).second) continue;

            std::string cat = m->Outer ? FormatDisplayLabel(UE3::Engine::GetObjectName(m->Outer)) : "General";
            grouped[cat].push_back({ FormatDisplayLabel(tag), tag });
        }

        s_Catalog.Mutators.clear();
        for (auto& kv : grouped) {
            std::sort(kv.second.begin(), kv.second.end(), [](const MutatorOption& a, const MutatorOption& b) {
                return a.Label < b.Label;
            });
            MutatorCategory cat{};
            cat.Name = kv.first;
            cat.Options.push_back({ "Default", "" });
            for (auto& opt : kv.second) {
                cat.Options.push_back(std::move(opt));
            }
            s_Catalog.Mutators.push_back(std::move(cat));
        }
    }

    s_Catalog.Loaded = !s_Catalog.Playlists.empty();
    Logger::Info("Discovered dynamic catalog: %zu arenas, %zu playlists, %zu mutator categories",
                 s_Catalog.Arenas.size(), s_Catalog.Playlists.size(), s_Catalog.Mutators.size());
}

static int ResolvePlaylistId(const ServerSettings& cfg) {
    const auto& pls = GameServer::Catalog().Playlists;
    if (cfg.PlaylistIndex >= 0 && cfg.PlaylistIndex < static_cast<int>(pls.size())) {
        return pls[cfg.PlaylistIndex].PlaylistId;
    }
    return 2;
}

std::string GameServer::BuildLaunchURL(const ServerSettings& cfg) {
    std::string mapName = "Park_P";
    if (cfg.CustomMap[0] != '\0') {
        mapName = cfg.CustomMap;
    } else if (cfg.ArenaIndex >= 0 && cfg.ArenaIndex < static_cast<int>(s_Catalog.Arenas.size())) {
        mapName = s_Catalog.Arenas[cfg.ArenaIndex].MapName;
    }

    std::string gameClass = "TAGame.GameInfo_Soccar_TA";
    int playlistId = ResolvePlaylistId(cfg);
    if (cfg.PlaylistIndex >= 0 && cfg.PlaylistIndex < static_cast<int>(s_Catalog.Playlists.size())) {
        const auto& pl = s_Catalog.Playlists[cfg.PlaylistIndex];
        if (!pl.GameClass.empty()) gameClass = pl.GameClass;
    }

    std::vector<std::string> tags;
    const int playerCount = std::clamp(cfg.TeamSize, 1, 4) * 2;
    tags.push_back("PlayerCount" + std::to_string(playerCount));

    for (const auto& cat : s_Catalog.Mutators) {
        if (cat.SelectedIndex > 0 && cat.SelectedIndex < static_cast<int>(cat.Options.size())) {
            const std::string& tag = cat.Options[cat.SelectedIndex].Tag;
            if (!tag.empty()) tags.push_back(tag);
        }
    }

    std::ostringstream oss;
    oss << mapName
        << "?Game=" << gameClass
        << "?Online"
        << "?Playlist=" << playlistId
        << "?NumPublicConnections=" << cfg.MaxConnections
        << "?NumOpenPublicConnections=" << cfg.MaxConnections
        << "?Listen";

    if (cfg.Port > 0 && cfg.Port != 7777) {
        oss << "?Port=" << cfg.Port;
    }
    if (cfg.Password[0] != '\0') {
        oss << "?Password=" << cfg.Password;
    }
    if (!tags.empty()) {
        oss << "?GameTags=";
        for (size_t i = 0; i < tags.size(); ++i) {
            if (i > 0) oss << ",";
            oss << tags[i];
        }
    }

    return oss.str();
}

void GameServer::DestroyLocalPlayerOnGameThread(void* viewportObj) {

    UE3::UObject* engine = UE3::Engine::FindLiveInstanceOfClass("GameEngine_TA");
    if (!engine) {
        engine = UE3::Engine::FindLiveInstanceOfClass("GameEngine");
    }
    if (engine && engine->Class) {
        int32_t gpOff = UE3::Engine::FindPropertyOffset(engine->Class, "GamePlayers");
        if (gpOff < 0) {

            UE3::UObject* lp = UE3::Engine::FindLiveInstanceOfClass("LocalPlayer_TA");
            if (!lp) lp = UE3::Engine::FindLiveInstanceOfClass("LocalPlayer");
            if (lp) {
                auto* baseBytes = reinterpret_cast<uint8_t*>(engine);
                for (int32_t off = 0x60; off <= 0x900; off += 8) {
                    if (!Memory::IsReadable(baseBytes + off, sizeof(UE3::TArray<UE3::UObject*>))) break;
                    auto* arr = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(baseBytes + off);
                    if (arr->Data && arr->Count >= 1 && arr->Count <= 4 && arr->Max >= arr->Count && arr->Max <= 32 &&
                        Memory::IsReadable(arr->Data, sizeof(UE3::UObject*))) {
                        if (arr->Data[0] == lp) {
                            gpOff = off;
                            Logger::Info("Located %s::GamePlayers via live LocalPlayer scan at +0x%X",
                                         UE3::Engine::GetObjectName(engine).c_str(), gpOff);
                            break;
                        }
                    }
                }
            }
        }

        if (gpOff >= 0) {
            auto* gamePlayers = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(engine) + gpOff
            );
            s_GamePlayersArray = gamePlayers;
            if (gamePlayers->IsValid() && gamePlayers->Count > 0) {
                const int32_t prevCount = gamePlayers->Count;
                s_SavedGamePlayersCount = prevCount;
                gamePlayers->Count = 0;
                Logger::Info("Removed %d LocalPlayer(s) from %s::GamePlayers (+0x%X)",
                             prevCount, UE3::Engine::GetObjectName(engine).c_str(), gpOff);
            }
        } else {
            Logger::Warn("Could not locate GamePlayers on %s", UE3::Engine::GetObjectName(engine->Class).c_str());
        }
    }

    auto* viewport = static_cast<UE3::UObject*>(viewportObj);
    if (viewport && viewport->Class) {
        const int32_t giOff = UE3::Engine::FindPropertyOffset(viewport->Class, "GlobalInteractions");
        if (giOff >= 0) {
            auto* interactions = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(viewport) + giOff
            );
            if (interactions->IsValid() && interactions->Count > 0) {
                const int32_t prevCount = interactions->Count;
                interactions->Count = 0;
                Logger::Info("Cleared %d UI/GlobalInteractions on %s (+0x%X)",
                             prevCount, UE3::Engine::GetObjectName(viewport).c_str(), giOff);
            }
        }
    }
}

void GameServer::StartMatch() {
    if (!s_EngineReady.load()) {
        Logger::Warn("Cannot start server: UE3 engine not ready yet");
        return;
    }
    const std::string url = BuildLaunchURL(s_Settings);
    {
        std::lock_guard<std::mutex> lock(s_CmdMutex);
        s_LastURL = url;
        PendingAction act{};
        act.Type = PendingActionType::StartMatch;
        act.StrArg = url;
        s_PendingActions.push(std::move(act));
    }
    Logger::Info("Queued StartMatch on 127.0.0.1:%d -> %s", s_Settings.Port, url.c_str());
}

void GameServer::ForceStartMatch() {
    if (State() != ServerState::Listening) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::ForceStart;
    s_PendingActions.push(std::move(act));
}

MatchTeamsSnapshot GameServer::GetTeamsSnapshot() {
    std::lock_guard<std::mutex> lock(s_SnapshotMutex);
    return s_TeamsSnapshot;
}

void GameServer::SetPlayerTeam(uintptr_t priPtr, int teamIndex) {
    if (priPtr == 0 || (teamIndex != 0 && teamIndex != 1)) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::SetPlayerTeam;
    act.TargetPtr = priPtr;
    act.IntArg = teamIndex;
    s_PendingActions.push(std::move(act));
}

void GameServer::AddTeamGoal(int teamIndex, int delta) {
    if ((teamIndex != 0 && teamIndex != 1) || delta == 0) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::AddTeamGoal;
    act.IntArg = teamIndex;
    act.IntArg2 = delta;
    s_PendingActions.push(std::move(act));
}

void GameServer::RenameBot(uintptr_t priPtr, const std::string& newName) {
    if (priPtr == 0 || newName.empty()) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::RenameBot;
    act.TargetPtr = priPtr;
    act.StrArg = newName;
    s_PendingActions.push(std::move(act));
}

void GameServer::RenameAllBots(const std::string& baseName) {
    if (baseName.empty()) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::RenameAllBots;
    act.StrArg = baseName;
    s_PendingActions.push(std::move(act));
}

using ProcessInternalFn = void (*)(void* obj, void* stack, void* result);
static ProcessInternalFn s_OrigProcessInternal = nullptr;
static void* s_ProcessInternalTrampoline = nullptr;

static void* s_NoOpFuncs[16] = {};
static int s_NoOpCount = 0;
static void* s_FalseFuncs[16] = {};
static int s_FalseCount = 0;
static void* s_TrueFuncs[8] = {};
static int s_TrueCount = 0;
static void* s_FnGetMatchTypeFromOptions = nullptr;
static UE3::UClass* s_ForcedMatchTypeClass = nullptr;

static void HookedProcessInternal(void* obj, void* stack, void* result) {
    if (stack) {
        void* fn = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(stack) + 0x18);
        if (fn) {
            if (fn == s_FnGetMatchTypeFromOptions && s_ForcedMatchTypeClass) {
                if (result) *reinterpret_cast<UE3::UClass**>(result) = s_ForcedMatchTypeClass;
                return;
            }
            if (GameServer::Settings().StartWithOnePlayer) {
                for (int i = 0; i < s_NoOpCount; ++i) {
                    if (s_NoOpFuncs[i] == fn) return;
                }
                for (int i = 0; i < s_FalseCount; ++i) {
                    if (s_FalseFuncs[i] == fn) {
                        if (result) *reinterpret_cast<uint32_t*>(result) = 0;
                        return;
                    }
                }
                for (int i = 0; i < s_TrueCount; ++i) {
                    if (s_TrueFuncs[i] == fn) {
                        if (result) *reinterpret_cast<uint32_t*>(result) = 1;
                        return;
                    }
                }
            }
        }
    }
    s_OrigProcessInternal(obj, stack, result);
}

static bool InstallProcessInternalHook(UE3::UFunction* sampleScriptFn) {
    if (s_OrigProcessInternal) return true;
    if (!sampleScriptFn) return false;

    const uintptr_t base = Memory::MainModuleBase();
    const auto text = Memory::GetSection(base, ".text");
    if (!text.Base) return false;
    const uintptr_t textStart = reinterpret_cast<uintptr_t>(text.Base);
    const uintptr_t textEnd = textStart + text.Size;

    uintptr_t targetAddr = 0;
    auto* fnBytes = reinterpret_cast<uint8_t*>(sampleScriptFn);
    for (int32_t off = 0x158; off >= 0x130; off -= 8) {
        const uintptr_t ptr = *reinterpret_cast<const uintptr_t*>(fnBytes + off);
        if (ptr >= textStart && ptr < textEnd) {
            targetAddr = ptr;
            break;
        }
    }
    if (!targetAddr) {
        Logger::Warn("Could not resolve ProcessInternal from UFunction::Func");
        return false;
    }

    auto* target = reinterpret_cast<uint8_t*>(targetAddr);
    static constexpr uint8_t kExpectedPrologue[12] = {
        0x40, 0x53, 0x55, 0x56, 0x57, 0x48, 0x81, 0xEC, 0xC8, 0x00, 0x00, 0x00
    };
    if (memcmp(target, kExpectedPrologue, 12) != 0) {
        Logger::Warn("ProcessInternal prologue mismatch at RVA 0x%llX",
                     static_cast<unsigned long long>(targetAddr - base));
        return false;
    }

    uint8_t* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;
    memcpy(tramp, kExpectedPrologue, 12);
    tramp[12] = 0xFF; tramp[13] = 0x25;
    tramp[14] = 0x00; tramp[15] = 0x00; tramp[16] = 0x00; tramp[17] = 0x00;
    const uintptr_t resumeAddr = targetAddr + 12;
    memcpy(tramp + 18, &resumeAddr, 8);
    FlushInstructionCache(GetCurrentProcess(), tramp, 32);

    s_ProcessInternalTrampoline = tramp;
    s_OrigProcessInternal = reinterpret_cast<ProcessInternalFn>(tramp);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, 12, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    target[0] = 0x48; target[1] = 0xB8;
    const uintptr_t hookAddr = reinterpret_cast<uintptr_t>(&HookedProcessInternal);
    memcpy(target + 2, &hookAddr, 8);
    target[10] = 0xFF; target[11] = 0xE0;
    DWORD tmp = 0;
    VirtualProtect(target, 12, oldProt, &tmp);
    FlushInstructionCache(GetCurrentProcess(), target, 12);

    Logger::Info("Installed UObject::ProcessInternal inline hook at RVA 0x%llX",
                 static_cast<unsigned long long>(targetAddr - base));
    return true;
}

static void RegisterProcessInternalOverrides(UE3::UClass* gameEventCls, UE3::UClass* matchTypeCls) {
    s_NoOpCount = 0;
    s_FalseCount = 0;
    s_TrueCount = 0;

    UE3::UFunction* sampleFn = nullptr;
    auto addNoOp = [&](UE3::UClass* cls, const char* name) {
        if (UE3::UFunction* fn = UE3::Engine::FindFunction(cls, name)) {
            if (!sampleFn) sampleFn = fn;
            if (s_NoOpCount < 16) s_NoOpFuncs[s_NoOpCount++] = fn;
        }
    };
    auto addFalse = [&](UE3::UClass* cls, const char* name) {
        if (UE3::UFunction* fn = UE3::Engine::FindFunction(cls, name)) {
            if (!sampleFn) sampleFn = fn;
            if (s_FalseCount < 16) s_FalseFuncs[s_FalseCount++] = fn;
        }
    };
    auto addTrue = [&](UE3::UClass* cls, const char* name) {
        if (UE3::UFunction* fn = UE3::Engine::FindFunction(cls, name)) {
            if (!sampleFn) sampleFn = fn;
            if (s_TrueCount < 8) s_TrueFuncs[s_TrueCount++] = fn;
        }
    };

    addNoOp(gameEventCls, "CheckAllTeamsForfeitState");
    addNoOp(gameEventCls, "CheckForForfeit");
    addNoOp(gameEventCls, "HandleTeamForfeit");
    addNoOp(gameEventCls, "OnTeamForfeited");
    if (UE3::UClass* teamCls = UE3::Engine::FindClass("Team_TA")) {
        addNoOp(teamCls, "Forfeit");
    }

    addFalse(gameEventCls, "CanCheckForfeitState");
    addFalse(gameEventCls, "ShouldTeamForfeitFromPlayerLeave");
    addFalse(matchTypeCls, "CanCheckForForfeit");
    addFalse(matchTypeCls, "CanCheckForForfeitSeries");
    addFalse(matchTypeCls, "ShouldCancelMatch");

    addTrue(gameEventCls, "AllTeamsHaveHumans");
    addTrue(matchTypeCls, "TeamsHaveEnoughHumans");

    if (InstallProcessInternalHook(sampleFn)) {
        Logger::Info("Registered ProcessInternal overrides: %d no-op, %d return-false, %d return-true",
                     s_NoOpCount, s_FalseCount, s_TrueCount);
    }
}

static void TriggerMatchStart(UE3::ProcessEventFn origPE, UE3::UObject* ge) {
    if (!origPE || !ge || !ge->Class) return;
    auto* geBytes = reinterpret_cast<uint8_t*>(ge);

    const int32_t stateOff = UE3::Engine::FindPropertyOffset(ge->Class, "ReplicatedStateName");
    auto getState = [&]() -> std::string {
        if (stateOff < 0) return "?";
        return UE3::Engine::GetNameString(*reinterpret_cast<const UE3::FName*>(geBytes + stateOff));
    };

    const std::string beforeState = getState();

    const int32_t minOff = UE3::Engine::FindPropertyOffset(ge->Class, "MinPlayers");
    if (minOff >= 0) {
        *reinterpret_cast<int32_t*>(geBytes + minOff) = 1;
    }
    const int32_t cdOff = UE3::Engine::FindPropertyOffset(ge->Class, "CountdownTime");
    if (cdOff >= 0) {
        *reinterpret_cast<int32_t*>(geBytes + cdOff) = 3;
    }
    const int32_t flagsOff = UE3::Engine::FindPropertyOffset(ge->Class, "bMultiplayer");
    if (flagsOff >= 0) {
        auto* flags = reinterpret_cast<uint32_t*>(geBytes + flagsOff);
        *flags &= ~0x2u;
        if (GameServer::Settings().FillWithAI) {
            *flags |= 0x8u;
        }
    }
    const int32_t readyOff = UE3::Engine::FindPropertyOffset(ge->Class, "bReadyToStartGame");
    if (readyOff >= 0) {
        *reinterpret_cast<uint32_t*>(geBytes + readyOff) |= 0x20000u;
    }

    for (const char* fnName : { "StartInitialCountDown", "StartCountDown", "StartMatch", "StartRound" }) {
        if (UE3::UFunction* fn = UE3::Engine::FindFunction(ge->Class, fnName)) {
            uint8_t empty[16] = {};
            origPE(ge, fn, empty, nullptr);
            const std::string cur = getState();
            Logger::Info("Called %s::%s() [state: %s -> %s]",
                         UE3::Engine::GetObjectName(ge).c_str(), fnName, beforeState.c_str(), cur.c_str());
            if (cur != beforeState && cur != "WaitingForPlayers" && cur != "Created") {
                return;
            }
        }
    }

    if (UE3::UFunction* fnGoto = UE3::Engine::FindFunction(ge->Class, "GotoStateInternal")) {
        UE3::FName countdownName = UE3::Engine::FindFName("Countdown");
        if (countdownName.Index > 0) {
            struct GotoParms { UE3::FName StateName; };
            GotoParms p{ countdownName };
            origPE(ge, fnGoto, &p, nullptr);
            Logger::Info("Called %s::GotoStateInternal(Countdown) [state: %s -> %s]",
                         UE3::Engine::GetObjectName(ge).c_str(), beforeState.c_str(), getState().c_str());
        }
    }
}

static bool IsEngineTraveling() {
    UE3::UObject* engine = UE3::Engine::FindLiveInstanceOfClass("GameEngine_TA");
    if (!engine) engine = UE3::Engine::FindLiveInstanceOfClass("GameEngine");
    if (!engine || !UE3::Engine::IsObjectAlive(engine)) return false;

    auto* bytes = reinterpret_cast<const uint8_t*>(engine);
    const int32_t unloadOff = UE3::Engine::FindPropertyOffset(engine->Class, "bUnloadingMap");
    if (unloadOff >= 0 && Memory::IsReadable(bytes + unloadOff, sizeof(uint32_t))) {
        const uint32_t flags = *reinterpret_cast<const uint32_t*>(bytes + unloadOff);
        // bUnloadingMap bitmask is 0x10
        if ((flags & 0x10u) != 0) return true;
    }
    const int32_t travelOff = UE3::Engine::FindPropertyOffset(engine->Class, "TravelURL");
    if (travelOff >= 0 && Memory::IsReadable(bytes + travelOff, sizeof(UE3::FString))) {
        const auto* travelUrl = reinterpret_cast<const UE3::FString*>(bytes + travelOff);
        if (travelUrl->Data && travelUrl->Count > 1) return true;
    }
    return false;
}

static bool IsGameEventUsable(UE3::UObject* ge) {
    if (!UE3::Engine::IsActorValid(ge)) return false;
    const int32_t flagsOff = UE3::Engine::FindPropertyOffset(ge->Class, "bMultiplayer");
    if (flagsOff >= 0) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(ge);
        if (Memory::IsReadable(bytes + flagsOff, sizeof(uint32_t))) {
            const uint32_t flags = *reinterpret_cast<const uint32_t*>(bytes + flagsOff);
            if ((flags & 0x4000u) != 0) return false; // bGameTearingDown
        }
    }
    return true;
}

static UE3::UObject* FindControllerForPRI(UE3::UObject* gameEvent, UE3::UObject* pri) {
    if (!UE3::Engine::IsActorValid(pri)) return nullptr;

    // UActor::Owner (+0xD8) on a PRI is typically its owning Controller.
    const int32_t ownerOff = UE3::Engine::FindPropertyOffset(pri->Class, "Owner");
    if (ownerOff >= 0) {
        UE3::UObject* owner = *reinterpret_cast<UE3::UObject**>(reinterpret_cast<uint8_t*>(pri) + ownerOff);
        if (UE3::Engine::IsActorValid(owner)) {
            UE3::UClass* ctrlCls = UE3::Engine::FindClass("Controller");
            if (ctrlCls && UE3::Engine::IsA(owner, ctrlCls)) {
                return owner;
            }
        }
    }

    // Fallback: scan GameEvent->Players for matching PlayerReplicationInfo
    if (IsGameEventUsable(gameEvent)) {
        const int32_t playersOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "Players");
        if (playersOff >= 0) {
            auto* players = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(gameEvent) + playersOff
            );
            if (players->IsValid() && players->Count > 0 && players->Count <= 64 &&
                Memory::IsReadable(players->Data, static_cast<size_t>(players->Count) * sizeof(UE3::UObject*))) {
                for (int32_t i = 0; i < players->Count; ++i) {
                    UE3::UObject* c = players->Data[i];
                    if (!UE3::Engine::IsActorValid(c)) continue;
                    const int32_t priOff = UE3::Engine::FindPropertyOffset(c->Class, "PlayerReplicationInfo");
                    if (priOff >= 0) {
                        UE3::UObject* cPri = *reinterpret_cast<UE3::UObject**>(reinterpret_cast<uint8_t*>(c) + priOff);
                        if (cPri == pri) return c;
                    }
                }
            }
        }
    }
    return nullptr;
}

static bool ApplyBotNameOnGameThread(UE3::ProcessEventFn origPE, UE3::UObject* pri, const std::string& newName) {
    if (!origPE || !UE3::Engine::IsActorValid(pri) || newName.empty()) return false;
    UE3::UFunction* fnSetName = UE3::Engine::FindFunction(pri->Class, "SetPlayerName");
    if (!fnSetName) return false;

    std::wstring wide = Utf8ToWide(newName);
    if (wide.empty()) return false;
    struct SetPlayerNameParms {
        UE3::FString S;
    };
    SetPlayerNameParms parms{ UE3::FString(wide.c_str()) };
    origPE(pri, fnSetName, &parms, nullptr);
    Logger::Info("Renamed bot PRI 0x%llX -> '%s'",
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pri)),
                 newName.c_str());
    return true;
}

static bool MovePlayerTeamOnGameThread(UE3::ProcessEventFn origPE, UE3::UObject* gameEvent, UE3::UObject* pri, int teamIndex) {
    if (!origPE || !IsGameEventUsable(gameEvent) || !UE3::Engine::IsActorValid(pri)) return false;
    if (teamIndex != 0 && teamIndex != 1) return false;

    UE3::UObject* controller = FindControllerForPRI(gameEvent, pri);
    if (!controller) return false;

    // Ensure bUnfairTeams is enabled so Rocket League does not reject the team switch.
    const int32_t teamFlagsOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "bAlwaysAutoSelectTeam");
    if (teamFlagsOff >= 0) {
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameEvent) + teamFlagsOff) |= 0x8u; // bUnfairTeams
    }

    if (UE3::UFunction* fnSetTeam = UE3::Engine::FindFunction(gameEvent->Class, "SetPlayerTeam")) {
        struct SetPlayerTeamParms {
            UE3::UObject* Player;
            int32_t Team;
        };
        SetPlayerTeamParms parms{ controller, teamIndex };
        origPE(gameEvent, fnSetTeam, &parms, nullptr);
        Logger::Info("Moved controller %s to team %d (%s)",
                     UE3::Engine::GetObjectName(controller).c_str(),
                     teamIndex, teamIndex == 0 ? "Blue" : "Orange");
        return true;
    }
    return false;
}

bool GameServer::ApplyMatchTypeOnGameThread(void* origPEPtr, void* gameEventObj) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(origPEPtr);
    auto* gameEvent = static_cast<UE3::UObject*>(gameEventObj);
    if (!origPE || !IsGameEventUsable(gameEvent)) return false;

    const char* targetMatchTypeClsName = s_Settings.Ranked ? "MatchType_PublicRanked_TA" : "MatchType_Public_TA";
    UE3::UClass* mtCls = UE3::Engine::FindClass(targetMatchTypeClsName);
    if (!mtCls) {
        Logger::Warn("ApplyMatchType: class '%s' not found", targetMatchTypeClsName);
        return false;
    }

    auto* geBytes = reinterpret_cast<uint8_t*>(gameEvent);
    const int32_t mtOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MatchType");
    const int32_t mtClsOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MatchTypeClass");
    const int32_t mtNameOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MatchTypeName");
    if (mtOff < 0) {
        Logger::Warn("ApplyMatchType: MatchType property offset not found");
        return false;
    }

    UE3::UObject* oldMt = *reinterpret_cast<UE3::UObject**>(geBytes + mtOff);
    if (UE3::Engine::IsObjectAlive(oldMt) && oldMt->Class == mtCls) {
        return false; // Already the exact online MatchType we want
    }

    if (UE3::Engine::IsObjectAlive(oldMt)) {
        if (UE3::UFunction* fnDestroyMt = UE3::Engine::FindFunction(oldMt->Class, "DestroyMatchType")) {
            uint8_t empty[16] = {};
            origPE(oldMt, fnDestroyMt, empty, nullptr);
        }
        *reinterpret_cast<UE3::UObject**>(geBytes + mtOff) = nullptr;
    }

    UE3::UObject* newMt = UE3::Engine::ConstructObject(mtCls, gameEvent);
    bool createdViaGameEvent = false;
    if (!newMt) {
        // Fallback: use GameEvent_TA::CreateMatchType() with GetMatchTypeFromOptions forced to targetMatchTypeClsName.
        // This constructs MatchType_Public_TA / MatchType_PublicRanked_TA using Rocket League's own native allocator!
        if (mtClsOff >= 0) {
            *reinterpret_cast<UE3::UClass**>(geBytes + mtClsOff) = mtCls;
        }
        UE3::UFunction* fnGetMt = UE3::Engine::FindFunction(gameEvent->Class, "GetMatchTypeFromOptions");
        UE3::UFunction* fnCreateMt = UE3::Engine::FindFunction(gameEvent->Class, "CreateMatchType");
        if (fnGetMt && fnCreateMt) {
            InstallGameEventHook(gameEvent);
            InstallProcessInternalHook(fnGetMt);
            s_FnGetMatchTypeFromOptions = fnGetMt;
            s_ForcedMatchTypeClass = mtCls;

            wchar_t opts[] = L"?Online";
            struct CreateMtParms { UE3::FString Options; };
            CreateMtParms p{ UE3::FString(opts) };
            origPE(gameEvent, fnCreateMt, &p, nullptr);

            s_ForcedMatchTypeClass = nullptr;
            newMt = *reinterpret_cast<UE3::UObject**>(geBytes + mtOff);
            createdViaGameEvent = (UE3::Engine::IsObjectAlive(newMt) && newMt->Class == mtCls);
        }
        if (!createdViaGameEvent) {
            Logger::Warn("ApplyMatchType: failed to construct %s (ConstructObject=null, CreateMatchType result=%s)",
                         targetMatchTypeClsName,
                         UE3::Engine::IsObjectAlive(newMt) ? UE3::Engine::GetObjectName(newMt->Class).c_str() : "null");
            return false;
        }
    }

    if (!createdViaGameEvent) {
        if (mtClsOff >= 0) {
            *reinterpret_cast<UE3::UClass**>(geBytes + mtClsOff) = mtCls;
        }
        *reinterpret_cast<UE3::UObject**>(geBytes + mtOff) = newMt;

        if (UE3::UFunction* fnInitMt = UE3::Engine::FindFunction(mtCls, "Init")) {
            wchar_t opts[] = L"";
            struct MatchTypeInitParms {
                UE3::UObject* InGameEvent;
                UE3::FString Options;
            };
            MatchTypeInitParms parms{ gameEvent, UE3::FString(opts) };
            origPE(newMt, fnInitMt, &parms, nullptr);
        }
    }

    auto* mtBytes = reinterpret_cast<uint8_t*>(newMt);
    const int32_t preOff = UE3::Engine::FindPropertyOffset(mtCls, "bPreAssignedTeams");
    if (preOff >= 0) {
        *reinterpret_cast<uint32_t*>(mtBytes + preOff) &= ~0x1u;
    }
    const int32_t waitOff = UE3::Engine::FindPropertyOffset(mtCls, "WaitForPlayersTime");
    if (waitOff >= 0) {
        *reinterpret_cast<int32_t*>(mtBytes + waitOff) = 3600;
    }
    if (s_Settings.StartWithOnePlayer) {
        const int32_t lobbyOff = UE3::Engine::FindPropertyOffset(mtCls, "LobbyTime");
        if (lobbyOff >= 0) {
            *reinterpret_cast<float*>(mtBytes + lobbyOff) = 2.0f;
        }
    }

    const int32_t srcNameOff = UE3::Engine::FindPropertyOffset(mtCls, "MatchTypeName");
    if (mtNameOff >= 0 && srcNameOff >= 0) {
        UE3::FName nameVal = *reinterpret_cast<const UE3::FName*>(mtBytes + srcNameOff);
        const std::string nameStr = UE3::Engine::GetNameString(nameVal);
        if (nameStr.empty() || nameStr == "None") {
            UE3::FName fallback = UE3::Engine::FindFName(s_Settings.Ranked ? "PublicRanked" : "Public");
            if (fallback.Index <= 0) fallback = UE3::Engine::FindFName("Online");
            if (fallback.Index > 0) {
                nameVal = fallback;
                *reinterpret_cast<UE3::FName*>(mtBytes + srcNameOff) = nameVal;
            }
        }
        *reinterpret_cast<UE3::FName*>(geBytes + mtNameOff) = nameVal;
    }

    InstallMatchTypeHook(newMt);
    InstallGameEventHook(gameEvent);
    if (s_Settings.StartWithOnePlayer) {
        RegisterProcessInternalOverrides(gameEvent->Class, mtCls);
    }

    if (UE3::UFunction* fnEvtMt = UE3::Engine::FindFunction(gameEvent->Class, "EventMatchTypeSet")) {
        struct EvtMtParms { UE3::UObject* GameEvent; };
        EvtMtParms ep{ gameEvent };
        origPE(gameEvent, fnEvtMt, &ep, nullptr);
    }

    Logger::Info("Switched %s MatchType -> %s (real online %s match)",
                 UE3::Engine::GetObjectName(gameEvent).c_str(),
                 targetMatchTypeClsName,
                 s_Settings.Ranked ? "Ranked" : "Casual");
    return true;
}

void GameServer::UpdateTeamsSnapshotOnGameThread(void* gameEventObj) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    auto* ge = static_cast<UE3::UObject*>(gameEventObj);

    MatchTeamsSnapshot snap{};
    if (!IsGameEventUsable(ge)) {
        std::lock_guard<std::mutex> lock(s_SnapshotMutex);
        s_TeamsSnapshot = std::move(snap);
        return;
    }

    snap.InMatch = true;
    auto* geBytes = reinterpret_cast<uint8_t*>(ge);

    const int32_t stateOff = UE3::Engine::FindPropertyOffset(ge->Class, "ReplicatedStateName");
    if (stateOff >= 0) {
        snap.StateName = UE3::Engine::GetNameString(*reinterpret_cast<const UE3::FName*>(geBytes + stateOff));
    }
    const bool preMatchState = snap.StateName.empty() || snap.StateName == "None" ||
                               snap.StateName == "Created" || snap.StateName == "WaitingForPlayers" ||
                               snap.StateName == "PreMatchLobby";
    snap.MatchStarted = !preMatchState;

    const int32_t teamsOff = UE3::Engine::FindPropertyOffset(ge->Class, "Teams");
    if (teamsOff >= 0) {
        auto* teams = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(geBytes + teamsOff);
        if (teams->IsValid() && teams->Count > 0 && teams->Count <= 8 &&
            Memory::IsReadable(teams->Data, static_cast<size_t>(teams->Count) * sizeof(UE3::UObject*))) {
            for (int32_t i = 0; i < teams->Count; ++i) {
                UE3::UObject* team = teams->Data[i];
                if (!UE3::Engine::IsActorValid(team)) continue;
                auto* tBytes = reinterpret_cast<const uint8_t*>(team);

                int32_t teamIdx = i;
                const int32_t idxOff = UE3::Engine::FindPropertyOffset(team->Class, "TeamIndex");
                if (idxOff >= 0) {
                    teamIdx = *reinterpret_cast<const int32_t*>(tBytes + idxOff);
                }
                int32_t score = 0;
                const int32_t scoreOff = UE3::Engine::FindPropertyOffset(team->Class, "Score");
                if (scoreOff >= 0) {
                    score = *reinterpret_cast<const int32_t*>(tBytes + scoreOff);
                }
                std::string tName;
                const int32_t customNameOff = UE3::Engine::FindPropertyOffset(team->Class, "CustomTeamName");
                if (customNameOff >= 0) {
                    tName = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(tBytes + customNameOff));
                }
                if (tName.empty()) {
                    const int32_t nameOff = UE3::Engine::FindPropertyOffset(team->Class, "TeamName");
                    if (nameOff >= 0) {
                        tName = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(tBytes + nameOff));
                    }
                }

                if (teamIdx == 0) {
                    snap.BlueScore = score;
                    if (!tName.empty()) snap.BlueName = tName;
                } else if (teamIdx == 1) {
                    snap.OrangeScore = score;
                    if (!tName.empty()) snap.OrangeName = tName;
                }
            }
        }
    }

    const int32_t prisOff = UE3::Engine::FindPropertyOffset(ge->Class, "PRIs");
    if (prisOff >= 0) {
        auto* pris = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(geBytes + prisOff);
        if (pris->IsValid() && pris->Count > 0 && pris->Count <= 64 &&
            Memory::IsReadable(pris->Data, static_cast<size_t>(pris->Count) * sizeof(UE3::UObject*))) {
            int autoBotCounter = 0;
            for (int32_t i = 0; i < pris->Count; ++i) {
                UE3::UObject* pri = pris->Data[i];
                if (!UE3::Engine::IsActorValid(pri)) continue;
                auto* pBytes = reinterpret_cast<const uint8_t*>(pri);

                MatchPlayerInfo info{};
                info.PriPtr = reinterpret_cast<uintptr_t>(pri);

                const int32_t nameOff = UE3::Engine::FindPropertyOffset(pri->Class, "PlayerName");
                if (nameOff >= 0) {
                    info.Name = ReadFStringAscii(*reinterpret_cast<const UE3::FString*>(pBytes + nameOff));
                }
                if (info.Name.empty()) {
                    info.Name = UE3::Engine::GetObjectName(pri);
                }

                const int32_t botOff = UE3::Engine::FindPropertyOffset(pri->Class, "bBot");
                if (botOff >= 0) {
                    const uint32_t flags = *reinterpret_cast<const uint32_t*>(pBytes + botOff);
                    info.IsBot = (flags & 0x40u) != 0; // UPlayerReplicationInfo::bBot BitMask=0x40
                }

                const int32_t teamOff = UE3::Engine::FindPropertyOffset(pri->Class, "Team");
                if (teamOff >= 0) {
                    UE3::UObject* teamObj = *reinterpret_cast<UE3::UObject* const*>(pBytes + teamOff);
                    if (UE3::Engine::IsActorValid(teamObj)) {
                        const int32_t idxOff = UE3::Engine::FindPropertyOffset(teamObj->Class, "TeamIndex");
                        if (idxOff >= 0) {
                            info.TeamIndex = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(teamObj) + idxOff);
                        }
                    }
                }

                const int32_t scoreOff = UE3::Engine::FindPropertyOffset(pri->Class, "Score");
                if (scoreOff >= 0) {
                    info.Score = *reinterpret_cast<const int32_t*>(pBytes + scoreOff);
                }
                const int32_t goalsOff = UE3::Engine::FindPropertyOffset(pri->Class, "MatchGoals");
                if (goalsOff >= 0) {
                    info.Goals = *reinterpret_cast<const int32_t*>(pBytes + goalsOff);
                }

                // Auto-assign human players to PreferredTeam if configured (Blue=0 / Orange=1)
                if (!info.IsBot && (s_Settings.PreferredTeam == 0 || s_Settings.PreferredTeam == 1)) {
                    if (s_AutoAssignedPRIs.find(info.PriPtr) == s_AutoAssignedPRIs.end()) {
                        if (info.TeamIndex != s_Settings.PreferredTeam) {
                            if (MovePlayerTeamOnGameThread(origPE, ge, pri, s_Settings.PreferredTeam)) {
                                info.TeamIndex = s_Settings.PreferredTeam;
                                s_AutoAssignedPRIs.insert(info.PriPtr);
                            }
                        } else {
                            s_AutoAssignedPRIs.insert(info.PriPtr);
                        }
                    }
                }

                // Auto-rename newly spawned bots if a default custom bot username is configured
                if (info.IsBot && s_Settings.DefaultBotName[0] != '\0') {
                    ++autoBotCounter;
                    if (s_AutoRenamedBotPRIs.find(info.PriPtr) == s_AutoRenamedBotPRIs.end()) {
                        std::string targetName = s_Settings.DefaultBotName;
                        if (autoBotCounter > 1) {
                            targetName += " " + std::to_string(autoBotCounter);
                        }
                        if (ApplyBotNameOnGameThread(origPE, pri, targetName)) {
                            info.Name = targetName;
                            s_AutoRenamedBotPRIs.insert(info.PriPtr);
                        }
                    }
                }

                snap.Players.push_back(std::move(info));
            }
        }
    }

    std::lock_guard<std::mutex> lock(s_SnapshotMutex);
    s_TeamsSnapshot = std::move(snap);
}

void GameServer::ProcessPendingActionsOnGameThread(void* viewportObj) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE) return;

    std::queue<PendingAction> actions;
    {
        std::lock_guard<std::mutex> lock(s_CmdMutex);
        std::swap(actions, s_PendingActions);
    }

    while (!actions.empty()) {
        PendingAction act = std::move(actions.front());
        actions.pop();

        switch (act.Type) {
        case PendingActionType::StartMatch: {
            // Remember the current GameEvent and GRI so we never reconfigure dying objects from the old match
            if (IsGameEventUsable(static_cast<UE3::UObject*>(s_ConfiguredGameEvent))) {
                s_PreviousGameEvent = s_ConfiguredGameEvent;
            } else {
                s_PreviousGameEvent = UE3::Engine::FindNewestLiveActorOfClass("GameEvent_Soccar_TA");
            }
            if (UE3::Engine::IsActorValid(static_cast<UE3::UObject*>(s_ConfiguredGRI))) {
                s_PreviousGRI = s_ConfiguredGRI;
            } else {
                s_PreviousGRI = UE3::Engine::FindNewestLiveActorOfClass("GRI_TA");
            }

            s_ConfiguredGameEvent = nullptr;
            s_ConfiguredGRI = nullptr;
            s_AwaitingNewMatch = true;
            s_MatchStartRequestMs = GetTickCount64();
            s_GriConfigured = false;
            s_HostPlayerRemoved = false;
            s_MatchAutoStarted = false;
            s_PlayersArrayOff = -1;
            s_FirstPlayerJoinMs = 0;
            s_LastScanMs = 0;
            s_LastSnapshotMs = 0;
            s_AutoAssignedPRIs.clear();
            s_AutoRenamedBotPRIs.clear();
            {
                std::lock_guard<std::mutex> lock(s_SnapshotMutex);
                s_TeamsSnapshot = MatchTeamsSnapshot{};
            }

            if (s_Settings.HeadlessHost) {
                DestroyLocalPlayerOnGameThread(viewportObj);
            }

            s_State.store(static_cast<int>(ServerState::Listening));
            ExecuteOnGameThread(viewportObj, Utf8ToWide("open " + act.StrArg));
            break;
        }
        case PendingActionType::ReturnToMenu: {
            s_ConfiguredGameEvent = nullptr;
            s_PreviousGameEvent = nullptr;
            s_ConfiguredGRI = nullptr;
            s_PreviousGRI = nullptr;
            s_AwaitingNewMatch = false;
            s_GriConfigured = false;
            s_HostPlayerRemoved = false;
            s_MatchAutoStarted = false;
            s_PlayersArrayOff = -1;
            s_FirstPlayerJoinMs = 0;
            s_AutoAssignedPRIs.clear();
            s_AutoRenamedBotPRIs.clear();
            {
                std::lock_guard<std::mutex> lock(s_SnapshotMutex);
                s_TeamsSnapshot = MatchTeamsSnapshot{};
            }
            s_State.store(static_cast<int>(ServerState::Ready));
            ExecuteOnGameThread(viewportObj, L"open MENU_Main_p");
            break;
        }
        case PendingActionType::ForceStart: {
            auto* ge = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
            if (IsGameEventUsable(ge)) {
                TriggerMatchStart(origPE, ge);
                s_MatchAutoStarted = true;
                UpdateTeamsSnapshotOnGameThread(ge);
            }
            break;
        }
        case PendingActionType::SetPlayerTeam: {
            auto* ge = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
            auto* pri = reinterpret_cast<UE3::UObject*>(act.TargetPtr);
            if (IsGameEventUsable(ge) && UE3::Engine::IsActorValid(pri)) {
                if (MovePlayerTeamOnGameThread(origPE, ge, pri, act.IntArg)) {
                    s_AutoAssignedPRIs.insert(act.TargetPtr);
                    UpdateTeamsSnapshotOnGameThread(ge);
                }
            }
            break;
        }
        case PendingActionType::AddTeamGoal: {
            auto* ge = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
            if (!IsGameEventUsable(ge)) break;

            const int32_t teamsOff = UE3::Engine::FindPropertyOffset(ge->Class, "Teams");
            if (teamsOff < 0) break;
            auto* teams = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(ge) + teamsOff
            );
            if (!teams->IsValid() || teams->Count <= 0 || teams->Count > 8 ||
                !Memory::IsReadable(teams->Data, static_cast<size_t>(teams->Count) * sizeof(UE3::UObject*))) {
                break;
            }

            UE3::UObject* targetTeam = nullptr;
            for (int32_t i = 0; i < teams->Count; ++i) {
                UE3::UObject* t = teams->Data[i];
                if (!UE3::Engine::IsActorValid(t)) continue;
                const int32_t idxOff = UE3::Engine::FindPropertyOffset(t->Class, "TeamIndex");
                const int32_t idx = (idxOff >= 0) ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(t) + idxOff) : i;
                if (idx == act.IntArg) {
                    targetTeam = t;
                    break;
                }
            }
            if (!targetTeam && act.IntArg >= 0 && act.IntArg < teams->Count && UE3::Engine::IsActorValid(teams->Data[act.IntArg])) {
                targetTeam = teams->Data[act.IntArg];
            }
            if (!targetTeam) break;

            if (act.IntArg2 > 0) {
                if (UE3::UFunction* fnScore = UE3::Engine::FindFunction(targetTeam->Class, "ScorePoint")) {
                    struct ScorePointParms { int32_t AdditionalScore; };
                    ScorePointParms p{ act.IntArg2 };
                    origPE(targetTeam, fnScore, &p, nullptr);
                    Logger::Info("Added %d goal(s) to %s team", act.IntArg2, act.IntArg == 0 ? "Blue" : "Orange");
                }
            } else {
                const int32_t scoreOff = UE3::Engine::FindPropertyOffset(targetTeam->Class, "Score");
                int32_t curScore = (scoreOff >= 0) ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(targetTeam) + scoreOff) : 0;
                int32_t newScore = (std::max)(0, curScore + act.IntArg2);
                if (UE3::UFunction* fnSetScore = UE3::Engine::FindFunction(targetTeam->Class, "SetScore")) {
                    struct SetScoreParms { int32_t Points; };
                    SetScoreParms p{ newScore };
                    origPE(targetTeam, fnSetScore, &p, nullptr);
                    Logger::Info("Set %s team score to %d", act.IntArg == 0 ? "Blue" : "Orange", newScore);
                }
            }
            UpdateTeamsSnapshotOnGameThread(ge);
            break;
        }
        case PendingActionType::RenameBot: {
            auto* ge = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
            auto* pri = reinterpret_cast<UE3::UObject*>(act.TargetPtr);
            if (UE3::Engine::IsActorValid(pri)) {
                const int32_t botOff = UE3::Engine::FindPropertyOffset(pri->Class, "bBot");
                const bool isBot = (botOff >= 0) && ((*reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(pri) + botOff) & 0x40u) != 0);
                if (isBot && ApplyBotNameOnGameThread(origPE, pri, act.StrArg)) {
                    s_AutoRenamedBotPRIs.insert(act.TargetPtr);
                    if (IsGameEventUsable(ge)) {
                        UpdateTeamsSnapshotOnGameThread(ge);
                    }
                }
            }
            break;
        }
        case PendingActionType::RenameAllBots: {
            auto* ge = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
            if (!IsGameEventUsable(ge) || act.StrArg.empty()) break;

            const int32_t prisOff = UE3::Engine::FindPropertyOffset(ge->Class, "PRIs");
            if (prisOff < 0) break;
            auto* pris = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(ge) + prisOff
            );
            if (!pris->IsValid() || pris->Count <= 0 || pris->Count > 64 ||
                !Memory::IsReadable(pris->Data, static_cast<size_t>(pris->Count) * sizeof(UE3::UObject*))) {
                break;
            }

            std::vector<UE3::UObject*> botPris;
            for (int32_t i = 0; i < pris->Count; ++i) {
                UE3::UObject* pri = pris->Data[i];
                if (!UE3::Engine::IsActorValid(pri)) continue;
                const int32_t botOff = UE3::Engine::FindPropertyOffset(pri->Class, "bBot");
                if (botOff >= 0 && ((*reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(pri) + botOff) & 0x40u) != 0)) {
                    botPris.push_back(pri);
                }
            }
            for (size_t i = 0; i < botPris.size(); ++i) {
                std::string name = (botPris.size() == 1)
                    ? act.StrArg
                    : (act.StrArg + " " + std::to_string(i + 1));
                if (ApplyBotNameOnGameThread(origPE, botPris[i], name)) {
                    s_AutoRenamedBotPRIs.insert(reinterpret_cast<uintptr_t>(botPris[i]));
                }
            }
            UpdateTeamsSnapshotOnGameThread(ge);
            break;
        }
        }
    }
}

void GameServer::ConfigureMatchOnGameThread() {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE || State() != ServerState::Listening) return;

    // Never touch actors while UE3 is mid-map-unload or pending travel.
    if (IsEngineTraveling()) return;

    const uint64_t now = GetTickCount64();

    // Validate cached GameEvent pointer every tick so we never dereference a GC'd / destroyed actor.
    if (s_ConfiguredGameEvent != nullptr && !IsGameEventUsable(static_cast<UE3::UObject*>(s_ConfiguredGameEvent))) {
        Logger::Info("Previous GameEvent destroyed -> resetting match configuration state");
        s_ConfiguredGameEvent = nullptr;
        s_ConfiguredGRI = nullptr;
        s_GriConfigured = false;
        s_HostPlayerRemoved = false;
        s_MatchAutoStarted = false;
        s_PlayersArrayOff = -1;
        s_FirstPlayerJoinMs = 0;
        s_AutoAssignedPRIs.clear();
        s_AutoRenamedBotPRIs.clear();
    }

    const uint64_t scanIntervalMs = (s_AwaitingNewMatch || s_ConfiguredGameEvent == nullptr || !s_GriConfigured) ? 50 : 200;
    if (now - s_LastScanMs < scanIntervalMs) return;
    s_LastScanMs = now;

    UE3::UObject* gameEvent = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
    if (!gameEvent) {
        const UE3::UObject* excludeGe = s_AwaitingNewMatch ? static_cast<const UE3::UObject*>(s_PreviousGameEvent) : nullptr;
        // If the old GameEvent was already destroyed and > 1.5s elapsed, allow reuse of the same memory address.
        if (excludeGe && !UE3::Engine::IsObjectAlive(excludeGe) && (now - s_MatchStartRequestMs >= 1500)) {
            excludeGe = nullptr;
        }
        gameEvent = UE3::Engine::FindNewestLiveActorOfClass("GameEvent_Soccar_TA", excludeGe);
        if (!gameEvent) {
            gameEvent = UE3::Engine::FindNewestLiveActorOfClass("GameEvent_Team_TA", excludeGe);
        }
        if (!IsGameEventUsable(gameEvent)) return;
    }

    if (s_ConfiguredGameEvent != gameEvent) {
        s_ConfiguredGameEvent = gameEvent;
        s_AwaitingNewMatch = false;
        s_PreviousGameEvent = nullptr;
        s_PlayersArrayOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "Players");
        const int targetPlaylistId = ResolvePlaylistId(s_Settings);

        auto* geBytes = reinterpret_cast<uint8_t*>(gameEvent);

        ApplyMatchTypeOnGameThread(s_OriginalProcessEvent, gameEvent);

        const int32_t flagsOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "bMultiplayer");
        if (flagsOff >= 0) {
            auto* flags = reinterpret_cast<uint32_t*>(geBytes + flagsOff);
            *flags |= 0x1u;   // bMultiplayer
            *flags &= ~0x2u;  // !bCountdownMessagesDisabled
            *flags &= ~0x8u;  // !bFillWithAI until kickoff
            *flags &= ~0x20u; // !bAllowReadyUp
            if (s_Settings.Ranked) {
                *flags |= 0x80u;  // bHasLeaveMatchPenalty
            } else {
                *flags &= ~0x80u;
            }
            *flags |= 0x100u; // bCanVoteToForfeit
            *flags |= 0x200u; // bAwardAchievements
            *flags &= ~0x400u; // !bIsBotMatch
        }
        const int32_t cdOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "CountdownTime");
        if (cdOff >= 0) {
            *reinterpret_cast<int32_t*>(geBytes + cdOff) = 3;
        }

        const int32_t teamFlagsOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "bAlwaysAutoSelectTeam");
        if (teamFlagsOff >= 0) {
            // Enable bUnfairTeams (0x8) so manual/preferred team selection is never blocked,
            // and bAlwaysAutoSelectTeam (0x10) so players enter teams smoothly.
            *reinterpret_cast<uint32_t*>(geBytes + teamFlagsOff) |= (0x8u | 0x10u);
        }

        const int teamSize = std::clamp(s_Settings.TeamSize, 1, 4);
        const int maxPlayers = teamSize * 2;
        const int minPlayers = s_Settings.StartWithOnePlayer ? 1 : maxPlayers;

        const int32_t minOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MinPlayers");
        if (minOff >= 0) {
            *reinterpret_cast<int32_t*>(geBytes + minOff) = minPlayers;
        }
        const int32_t maxOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MaxPlayers");
        if (maxOff >= 0) {
            *reinterpret_cast<int32_t*>(geBytes + maxOff) = maxPlayers;
        }
        Logger::Info("Set %s::MinPlayers=%d MaxPlayers=%d (%dv%d)",
                     UE3::Engine::GetObjectName(gameEvent).c_str(), minPlayers, maxPlayers, teamSize, teamSize);

        for (UE3::UObject* pl : UE3::Engine::FindAllLiveInstancesOfClass("GameSettingPlaylist_X")) {
            if (!UE3::Engine::IsObjectAlive(pl)) continue;
            auto* plBytes = reinterpret_cast<uint8_t*>(pl);
            const int32_t idOff = UE3::Engine::FindPropertyOffset(pl->Class, "PlaylistId");
            if (idOff < 0) continue;
            if (*reinterpret_cast<const int32_t*>(plBytes + idOff) == targetPlaylistId) {
                const int32_t pcOff = UE3::Engine::FindPropertyOffset(pl->Class, "PlayerCount");
                if (pcOff >= 0) {
                    *reinterpret_cast<int32_t*>(plBytes + pcOff) = maxPlayers;
                }
            }
        }
        if (UE3::UFunction* fnReadyUp = UE3::Engine::FindFunction(gameEvent->Class, "SetAllowReadyUp")) {
            uint32_t bAllow = 0;
            origPE(gameEvent, fnReadyUp, &bAllow, nullptr);
        }

        const int32_t mtsOff = UE3::Engine::FindPropertyOffset(gameEvent->Class, "MaxTeamSize");
        if (mtsOff >= 0) {
            *reinterpret_cast<int32_t*>(geBytes + mtsOff) = teamSize;
        }

        if (UE3::UObject* ds = UE3::Engine::FindLiveInstanceOfClass("OnlineGameDedicatedServer_TA")) {
            if (UE3::Engine::IsObjectAlive(ds)) {
                const int32_t cplOff = UE3::Engine::FindPropertyOffset(ds->Class, "CurrentPlaylistId");
                if (cplOff >= 0) {
                    *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(ds) + cplOff) = targetPlaylistId;
                }
                const int32_t mutOff = UE3::Engine::FindPropertyOffset(ds->Class, "MutatorIndex");
                if (mutOff >= 0) {
                    *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(ds) + mutOff) = 0;
                }
                if (UE3::UFunction* fnSetPl = UE3::Engine::FindFunction(ds->Class, "SetPlaylist")) {
                    struct SetPlParms { int32_t PlaylistId; };
                    SetPlParms p{ targetPlaylistId };
                    origPE(ds, fnSetPl, &p, nullptr);
                    Logger::Info("Called OnlineGameDedicatedServer_TA::SetPlaylist(%d)", targetPlaylistId);
                }
            }
        }
    } else {
        // Guard against UE3's InitGame/PostBeginPlay overwriting MatchType back to Exhibition (Offline) or LAN!
        if (ApplyMatchTypeOnGameThread(s_OriginalProcessEvent, gameEvent)) {
            s_GriConfigured = false;
        }
    }

    if (!s_GriConfigured && s_ConfiguredGameEvent != nullptr) {
        const UE3::UObject* excludeGri = static_cast<const UE3::UObject*>(s_PreviousGRI);
        if (excludeGri && !UE3::Engine::IsObjectAlive(excludeGri)) {
            excludeGri = nullptr;
        }
        UE3::UObject* gri = UE3::Engine::FindNewestLiveActorOfClass("GRI_TA", excludeGri);
        if (!gri) {
            gri = UE3::Engine::FindNewestLiveActorOfClass("GRI_X", excludeGri);
        }
        if (UE3::Engine::IsActorValid(gri)) {
            const int targetPlaylistId = ResolvePlaylistId(s_Settings);
            auto* griBytes = reinterpret_cast<uint8_t*>(gri);

            if (UE3::UFunction* fnSetGameData = UE3::Engine::FindFunction(gri->Class, "SetGameData")) {
                struct SetGameDataParms {
                    int32_t NewPlaylistID;
                    int32_t MutatorIndex;
                };
                SetGameDataParms p{ targetPlaylistId, 0 };
                origPE(gri, fnSetGameData, &p, nullptr);
            }

            const int32_t repPlOff = UE3::Engine::FindPropertyOffset(gri->Class, "ReplicatedGamePlaylist");
            if (repPlOff >= 0) {
                *reinterpret_cast<int32_t*>(griBytes + repPlOff) = targetPlaylistId;
            }
            const int32_t repMutOff = UE3::Engine::FindPropertyOffset(gri->Class, "ReplicatedGameMutatorIndex");
            if (repMutOff >= 0) {
                *reinterpret_cast<int32_t*>(griBytes + repMutOff) = 0;
            }

            if (UE3::UFunction* fnSetGuid = UE3::Engine::FindFunction(gri->Class, "SetMatchGUID")) {
                wchar_t guidStr[] = L"NihonMatch";
                struct SetGuidParms { UE3::FString Id; };
                SetGuidParms gp{ UE3::FString(guidStr) };
                origPE(gri, fnSetGuid, &gp, nullptr);
            }

            if (UE3::UFunction* fnHandleMt = UE3::Engine::FindFunction(gri->Class, "HandleMatchTypeSet")) {
                struct HandleMtParms {
                    UE3::UObject* GameEvent;
                    uint8_t Pad[24];
                };
                HandleMtParms hp{};
                hp.GameEvent = static_cast<UE3::UObject*>(s_ConfiguredGameEvent);
                origPE(gri, fnHandleMt, &hp, nullptr);
            }

            s_ConfiguredGRI = gri;
            s_PreviousGRI = nullptr;
            s_GriConfigured = true;
            Logger::Info("Synced %s -> ReplicatedGamePlaylist=%d (online match state active)",
                         UE3::Engine::GetObjectName(gri).c_str(), targetPlaylistId);
        }
    }

    if (s_Settings.HeadlessHost && !s_HostPlayerRemoved) {
        UE3::UFunction* fnRemovePlayer = UE3::Engine::FindFunction(gameEvent->Class, "RemovePlayer");
        UE3::UClass* localPlayerCls = UE3::Engine::FindClass("LocalPlayer");
        if (!fnRemovePlayer) {
            s_HostPlayerRemoved = true;
        } else {
            auto pcs = UE3::Engine::FindAllLiveInstancesOfClass("PlayerController_TA");
            for (UE3::UObject* pc : pcs) {
                if (!UE3::Engine::IsActorValid(pc) || !pc->Outer) continue;
                const std::string pcName = UE3::Engine::GetObjectName(pc);
                if (pcName != "PlayerController_TA_0") {
                    const int32_t playerOff = UE3::Engine::FindPropertyOffset(pc->Class, "Player");
                    if (playerOff < 0) continue;
                    UE3::UObject* playerObj = *reinterpret_cast<UE3::UObject**>(reinterpret_cast<uint8_t*>(pc) + playerOff);
                    if (!UE3::Engine::IsObjectAlive(playerObj) || !localPlayerCls || !UE3::Engine::IsA(playerObj, localPlayerCls)) {
                        continue;
                    }
                }

                struct RemovePlayerParms {
                    UE3::UObject* InPlayer;
                };
                RemovePlayerParms parms{ pc };
                origPE(gameEvent, fnRemovePlayer, &parms, nullptr);
                s_HostPlayerRemoved = true;
                Logger::Info("Removed host local PlayerController %s from %s",
                             pcName.c_str(),
                             UE3::Engine::GetObjectName(gameEvent).c_str());
                break;
            }
        }
    }

    // Refresh live teams/players/scores snapshot and apply preferred team / bot renames
    if (now - s_LastSnapshotMs >= 200) {
        s_LastSnapshotMs = now;
        UpdateTeamsSnapshotOnGameThread(gameEvent);
    }

    // Auto-start countdown once required players have joined
    if (!s_MatchAutoStarted && s_GriConfigured && (!s_Settings.HeadlessHost || s_HostPlayerRemoved)) {
        if (s_PlayersArrayOff >= 0) {
            auto* players = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                reinterpret_cast<uint8_t*>(gameEvent) + s_PlayersArrayOff
            );
            const int requiredPlayers = s_Settings.StartWithOnePlayer
                ? 1
                : (std::clamp(s_Settings.TeamSize, 1, 4) * 2);
            if (players->IsValid() && players->Count >= requiredPlayers) {
                if (s_FirstPlayerJoinMs == 0) {
                    s_FirstPlayerJoinMs = now;
                    Logger::Info("Required players joined (%d/%d) -> waiting 2s before 3-2-1 kickoff",
                                 players->Count, requiredPlayers);
                } else if (now - s_FirstPlayerJoinMs >= 2000) {
                    s_MatchAutoStarted = true;
                    Logger::Info("Clients loaded -> starting 3-2-1 kickoff!");
                    TriggerMatchStart(origPE, gameEvent);
                }
            }
        }
    }
}

void GameServer::RestartMatch() {
    StartMatch();
}

void GameServer::ReturnToMenu() {
    if (!s_EngineReady.load()) return;
    Logger::Info("Queuing stop Listen Server -> returning to MENU_Main_p");
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    PendingAction act{};
    act.Type = PendingActionType::ReturnToMenu;
    s_PendingActions.push(std::move(act));
}

void GameServer::QueueCommand(const std::wstring& cmd) {
    if (cmd.empty()) return;
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    s_PendingCommands.push(cmd);
}

void GameServer::QueueCommandUtf8(const std::string& cmd) {
    QueueCommand(Utf8ToWide(cmd));
}

std::string GameServer::LastLaunchedURL() {
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    return s_LastURL;
}

bool GameServer::InstallViewportHook(void* viewportObj) {
    auto* viewport = static_cast<UE3::UObject*>(viewportObj);
    if (!viewport || !Memory::IsReadable(viewport, sizeof(UE3::UObject)) || !viewport->VfTable) {
        return false;
    }
    if (s_HookedSlot) {
        return true;
    }

    s_FnViewportConsoleCommand = UE3::Engine::FindFunction(viewport->Class, "ConsoleCommand");
    if (!s_FnViewportConsoleCommand) {
        Logger::Warn("GameViewportClient::ConsoleCommand not found yet");
        return false;
    }

    void** slot = &viewport->VfTable[67];
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        Logger::Error("VirtualProtect failed on GameViewportClient vtable[67]");
        return false;
    }

    s_OriginalProcessEvent = *slot;
    *slot = reinterpret_cast<void*>(&GameServer::HookedProcessEvent);
    s_HookedSlot = slot;

    DWORD tmp = 0;
    VirtualProtect(slot, sizeof(void*), oldProt, &tmp);

    Logger::Info("Installed GameThread hook on GameViewportClient (ready to host)");
    if (s_Settings.HeadlessHost) {
        s_PendingStripLocalPlayer.store(true);
    }
    s_EngineReady.store(true);
    s_State.store(static_cast<int>(ServerState::Ready));
    return true;
}

void GameServer::RemoveViewportHook() {
    auto restore = [](void**& slot, void* orig) {
        if (!slot || !orig) return;
        DWORD oldProt = 0;
        if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            *slot = orig;
            DWORD tmp = 0;
            VirtualProtect(slot, sizeof(void*), oldProt, &tmp);
        }
        slot = nullptr;
    };
    restore(s_HookedSlot, s_OriginalProcessEvent);
    restore(s_GameEventHookedSlot, s_GameEventOrigPE);
    restore(s_MatchTypeHookedSlot, s_MatchTypeOrigPE);
}

void GameServer::InstallGameEventHook(void* gameEventObj) {
    auto* obj = static_cast<UE3::UObject*>(gameEventObj);
    if (!obj || !obj->VfTable) return;
    void** slot = &obj->VfTable[67];
    if (*slot == reinterpret_cast<void*>(&GameServer::HookedGameEventPE)) return;
    DWORD oldProt = 0;
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        if (!s_GameEventOrigPE) s_GameEventOrigPE = *slot;
        *slot = reinterpret_cast<void*>(&GameServer::HookedGameEventPE);
        s_GameEventHookedSlot = slot;
        DWORD tmp = 0;
        VirtualProtect(slot, sizeof(void*), oldProt, &tmp);
        Logger::Info("Installed GameEvent ProcessEvent hook (anti-forfeit active)");
    }
}

void GameServer::InstallMatchTypeHook(void* matchTypeObj) {
    auto* obj = static_cast<UE3::UObject*>(matchTypeObj);
    if (!obj || !obj->VfTable) return;
    void** slot = &obj->VfTable[67];
    if (*slot == reinterpret_cast<void*>(&GameServer::HookedMatchTypePE)) return;
    DWORD oldProt = 0;
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        if (!s_MatchTypeOrigPE) s_MatchTypeOrigPE = *slot;
        *slot = reinterpret_cast<void*>(&GameServer::HookedMatchTypePE);
        s_MatchTypeHookedSlot = slot;
        DWORD tmp = 0;
        VirtualProtect(slot, sizeof(void*), oldProt, &tmp);
        Logger::Info("Installed MatchType ProcessEvent hook (anti-cancel/forfeit active)");
    }
}

void GameServer::HookedGameEventPE(void* obj, void* func, void* parms, void* result) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_GameEventOrigPE);
    if (!origPE) return;

    if (func == s_FnGetMatchTypeFromOptions && s_ForcedMatchTypeClass) {
        if (parms) {
            *reinterpret_cast<UE3::UClass**>(reinterpret_cast<uint8_t*>(parms) + sizeof(UE3::FString)) = s_ForcedMatchTypeClass;
        }
        return;
    }

    if (s_Settings.StartWithOnePlayer && func) {
        const std::string fnName = UE3::Engine::GetObjectName(static_cast<UE3::UObject*>(func));
        if (fnName == "CheckAllTeamsForfeitState" || fnName == "CheckForForfeit" ||
            fnName == "HandleTeamForfeit" || fnName == "OnTeamForfeited") {
            return;
        }
        if (fnName == "CanCheckForfeitState") {
            if (parms) *reinterpret_cast<uint32_t*>(parms) = 0;
            return;
        }
        if (fnName == "AllTeamsHaveHumans") {
            if (parms) *reinterpret_cast<uint32_t*>(parms) = 1;
            return;
        }
    }

    origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);
}

void GameServer::HookedMatchTypePE(void* obj, void* func, void* parms, void* result) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_MatchTypeOrigPE);
    if (!origPE) return;

    if (s_Settings.StartWithOnePlayer && func) {
        const std::string fnName = UE3::Engine::GetObjectName(static_cast<UE3::UObject*>(func));
        if (fnName == "CanCheckForForfeit" || fnName == "CanCheckForForfeitSeries" ||
            fnName == "ShouldCancelMatch") {
            if (parms) *reinterpret_cast<uint32_t*>(parms) = 0;
            return;
        }
        if (fnName == "TeamsHaveEnoughHumans") {
            if (parms) *reinterpret_cast<uint32_t*>(parms) = 1;
            return;
        }
    }

    origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);
}

void GameServer::ExecuteOnGameThread(void* viewportObj, const std::wstring& cmd) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE || !viewportObj || !s_FnViewportConsoleCommand || cmd.empty()) {
        return;
    }

    std::wstring copy = cmd;
    struct ConsoleCmdParms {
        UE3::FString Command;
        UE3::FString ReturnValue;
    };
    ConsoleCmdParms parms{};
    parms.Command = UE3::FString(copy.c_str());

    // Temporarily restore GamePlayers->Count during ConsoleCommand so UGameViewportClient::ConsoleCommand
    // has a valid Player pointer (prevents null deref at call [rax + 0x2C8]).
    auto* gp = static_cast<UE3::TArray<UE3::UObject*>*>(s_GamePlayersArray);
    bool restoredGp = false;
    if (gp && gp->IsValid() && gp->Count == 0 && s_SavedGamePlayersCount > 0 && gp->Max >= s_SavedGamePlayersCount) {
        gp->Count = s_SavedGamePlayersCount;
        restoredGp = true;
    }

    origPE(static_cast<UE3::UObject*>(viewportObj),
           static_cast<UE3::UFunction*>(s_FnViewportConsoleCommand),
           &parms, nullptr);

    if (restoredGp && s_Settings.HeadlessHost) {
        gp->Count = 0;
    }

    Logger::Info("Exec: %ls", cmd.c_str());
}

void GameServer::HookedProcessEvent(void* obj, void* func, void* parms, void* result) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE) return;

    if (s_InHook.exchange(true)) {
        origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);
        return;
    }

    if (s_PendingStripLocalPlayer.exchange(false)) {
        DestroyLocalPlayerOnGameThread(obj);
    }
    if (s_Settings.HeadlessHost && s_GamePlayersArray) {
        auto* gp = static_cast<UE3::TArray<UE3::UObject*>*>(s_GamePlayersArray);
        if (gp->IsValid() && gp->Count > 0) {
            gp->Count = 0;
        }
    }

    // Process queued StartMatch / Restart / Team / Goal / BotRename actions FIRST on the GameThread
    ProcessPendingActionsOnGameThread(obj);

    // Drain any queued console commands BEFORE scanning/configuring the active match
    for (;;) {
        std::wstring cmd;
        {
            std::lock_guard<std::mutex> lock(s_CmdMutex);
            if (s_PendingCommands.empty()) break;
            cmd = std::move(s_PendingCommands.front());
            s_PendingCommands.pop();
        }
        ExecuteOnGameThread(obj, cmd);
    }

    ConfigureMatchOnGameThread();

    origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);
    s_InHook.store(false);
}

DWORD WINAPI GameServer::WorkerThread(LPVOID) {
    Logger::Info("Nihon Rocket League Gameserver initializing...");
    PatchNetworkEncryptionChecks();
    while (s_Running.load() && !s_EngineReady.load()) {
        if (UE3::Engine::Init()) {
            DiscoverCatalog();
            UE3::UObject* viewport = UE3::Engine::FindLiveInstanceOfClass("GameViewportClient_TA");
            if (!viewport) {
                viewport = UE3::Engine::FindLiveInstanceOfClass("GameViewportClient");
            }
            if (viewport && InstallViewportHook(viewport)) {
                if (!s_Catalog.Loaded) {
                    DiscoverCatalog();
                }
                break;
            }
        }
        Sleep(400);
    }
    return 0;
}

}

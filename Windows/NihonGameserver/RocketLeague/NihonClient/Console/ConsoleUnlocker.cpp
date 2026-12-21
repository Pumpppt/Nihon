#include "ConsoleUnlocker.h"
#include "ConsoleOverlay.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"
#include "../UE3/UE3Engine.h"

#include <cstdio>

namespace NihonConsole {

void ConsoleUnlocker::Start(HMODULE selfModule) {
    if (s_Running.exchange(true)) {
        return;
    }
    s_SelfModule = selfModule;
    ConsoleOverlay::Init();
    s_Thread = CreateThread(nullptr, 0, &ConsoleUnlocker::WorkerThread, nullptr, 0, nullptr);
    if (GetConsoleWindow() != nullptr) {
        s_StdinThread = CreateThread(nullptr, 0, &ConsoleUnlocker::StdinThread, nullptr, 0, nullptr);
    }
}

void ConsoleUnlocker::Stop() {
    s_Running.store(false);
    ConsoleOverlay::Shutdown();
    RemoveViewportHook();
    if (s_Thread) {
        WaitForSingleObject(s_Thread, 2000);
        CloseHandle(s_Thread);
        s_Thread = nullptr;
    }
    if (s_StdinThread) {
        TerminateThread(s_StdinThread, 0);
        CloseHandle(s_StdinThread);
        s_StdinThread = nullptr;
    }
}

void ConsoleUnlocker::QueueCommand(const std::wstring& cmd) {
    if (cmd.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(s_CmdMutex);
    s_PendingCommands.push(cmd);
}

ConsoleConfig ConsoleUnlocker::LoadConfig(HMODULE selfModule) {
    ConsoleConfig cfg;
    wchar_t path[MAX_PATH] = {};
    if (GetModuleFileNameW(selfModule, path, MAX_PATH) == 0) {
        return cfg;
    }

    std::wstring iniPath(path);
    size_t slash = iniPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        iniPath.resize(slash + 1);
    }
    iniPath += L"NihonClient.ini";

    wchar_t buf[64] = {};
    if (GetPrivateProfileStringW(L"Console", L"ConsoleKey", L"F8", buf, 64, iniPath.c_str()) > 0) {
        cfg.ConsoleKey = buf;
    }
    if (GetPrivateProfileStringW(L"Console", L"TypeKey", L"F1", buf, 64, iniPath.c_str()) > 0) {
        cfg.TypeKey = buf;
    }
    return cfg;
}

void ConsoleUnlocker::ApplyKeys(void* consoleObj, const ConsoleConfig& cfg) {
    auto* console = static_cast<UE3::UObject*>(consoleObj);
    if (!console || !Memory::IsReadable(console, sizeof(UE3::UObject)) || !console->Class) {
        return;
    }

    const int32_t consoleKeyOff = UE3::Engine::FindPropertyOffset(console->Class, "ConsoleKey");
    const int32_t typeKeyOff = UE3::Engine::FindPropertyOffset(console->Class, "TypeKey");

    const int32_t consoleKeyIdx = UE3::Engine::FindNameIndex(cfg.ConsoleKey.c_str());
    const int32_t typeKeyIdx = UE3::Engine::FindNameIndex(cfg.TypeKey.c_str());

    if (consoleKeyOff >= 0 && consoleKeyIdx >= 0) {
        auto* keyField = reinterpret_cast<UE3::FName*>(reinterpret_cast<uint8_t*>(console) + consoleKeyOff);
        if (keyField->Index != consoleKeyIdx) {
            *keyField = UE3::FName(consoleKeyIdx, 0);
            Logger::Info("Set ConsoleKey=%ls (FName %d) at +0x%X", cfg.ConsoleKey.c_str(), consoleKeyIdx, consoleKeyOff);
        }
    }

    if (typeKeyOff >= 0 && typeKeyIdx >= 0) {
        auto* keyField = reinterpret_cast<UE3::FName*>(reinterpret_cast<uint8_t*>(console) + typeKeyOff);
        if (keyField->Index != typeKeyIdx) {
            *keyField = UE3::FName(typeKeyIdx, 0);
            Logger::Info("Set TypeKey=%ls (FName %d) at +0x%X", cfg.TypeKey.c_str(), typeKeyIdx, typeKeyOff);
        }
    }
}

bool ConsoleUnlocker::InstallViewportHook(void* viewportObj) {
    auto* viewport = static_cast<UE3::UObject*>(viewportObj);
    if (!viewport || !Memory::IsReadable(viewport, sizeof(UE3::UObject)) || !viewport->VfTable) {
        return false;
    }
    if (s_HookedSlot) {
        return true;
    }

    void** slot = &viewport->VfTable[67];
    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
        Logger::Error("VirtualProtect failed on GameViewportClient vtable[67] (err=%lu)", GetLastError());
        return false;
    }

    s_OriginalProcessEvent = *slot;
    *slot = reinterpret_cast<void*>(&ConsoleUnlocker::HookedProcessEvent);
    s_HookedSlot = slot;
    s_ViewportObj = viewportObj;

    DWORD tmp = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &tmp);

    Logger::Info("Installed GameThread ProcessEvent hook on GameViewportClient vtable[67]");
    return true;
}

void ConsoleUnlocker::RemoveViewportHook() {
    if (!s_HookedSlot || !s_OriginalProcessEvent) {
        return;
    }
    DWORD oldProtect = 0;
    if (VirtualProtect(s_HookedSlot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
        *s_HookedSlot = s_OriginalProcessEvent;
        DWORD tmp = 0;
        VirtualProtect(s_HookedSlot, sizeof(void*), oldProtect, &tmp);
    }
    s_HookedSlot = nullptr;
}

bool ConsoleUnlocker::UnlockOnGameThread(void* viewportObj) {
    auto* viewport = static_cast<UE3::UObject*>(viewportObj);
    if (!viewport || !viewport->Class) {
        return false;
    }
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE) {
        return false;
    }

    const int32_t viewportConsoleOff = UE3::Engine::FindPropertyOffset(viewport->Class, "ViewportConsole");
    if (viewportConsoleOff < 0) {
        Logger::Warn("Could not find ViewportConsole property on %s", UE3::Engine::GetObjectName(viewport->Class).c_str());
        return false;
    }

    auto** viewportConsoleSlot = reinterpret_cast<UE3::UObject**>(
        reinterpret_cast<uint8_t*>(viewport) + viewportConsoleOff
    );

    UE3::UObject* console = *viewportConsoleSlot;
    if (!console) {
        UE3::UClass* consoleClass = UE3::Engine::FindClass("Console");
        if (!consoleClass) {
            Logger::Warn("Could not find Class Engine.Console");
            return false;
        }

        if (UE3::UObject* cdo = UE3::Engine::FindObjectByFullName("Console Engine.Default__Console")) {
            ApplyKeys(cdo, s_Config);
        }

        console = UE3::Engine::ConstructObject(consoleClass, viewport);
        if (!console) {
            Logger::Error("StaticConstructObject(Engine.Console) returned null");
            return false;
        }

        *viewportConsoleSlot = console;
        Logger::Info("Constructed UConsole at 0x%llX and attached to %s (+0x%X)",
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(console)),
                     UE3::Engine::GetObjectFullName(viewport).c_str(),
                     viewportConsoleOff);
    }

    s_ConsoleObj = console;
    ApplyKeys(console, s_Config);

    if (UE3::UFunction* fnInit = UE3::Engine::FindFunction(console->Class, "Initialized")) {
        uint8_t emptyParms[16] = {};
        origPE(console, fnInit, emptyParms, nullptr);
        Logger::Info("Called UConsole::Initialized()");
    }

    if (UE3::UFunction* fnBuildAC = UE3::Engine::FindFunction(console->Class, "BuildRuntimeAutoCompleteList")) {
        uint32_t bForce = 1;
        origPE(console, fnBuildAC, &bForce, nullptr);
    }
    {
        struct FAutoCompleteCommand {
            UE3::FString Command;
            UE3::FString Desc;
        };
        std::vector<GameCommandEntry> gameCmds;
        auto readList = [&](const char* propName) {
            const int32_t off = UE3::Engine::FindPropertyOffset(console->Class, propName);
            if (off < 0) return;
            auto* arr = reinterpret_cast<UE3::TArray<FAutoCompleteCommand>*>(
                reinterpret_cast<uint8_t*>(console) + off
            );
            if (!arr->IsValid() || arr->Num() <= 0 || arr->Num() > 4096) return;
            for (int32_t i = 0; i < arr->Num(); ++i) {
                const auto& item = (*arr)[i];
                if (!item.Command.Data || item.Command.Count <= 1 || !Memory::IsReadable(item.Command.Data, sizeof(wchar_t))) {
                    continue;
                }
                std::string cmd;
                for (int32_t c = 0; c < item.Command.Count - 1 && c < 128 && item.Command.Data[c]; ++c) {
                    wchar_t ch = item.Command.Data[c];
                    cmd.push_back((ch >= 0 && ch < 128) ? static_cast<char>(ch) : '?');
                }
                std::string desc;
                if (item.Desc.Data && item.Desc.Count > 1 && Memory::IsReadable(item.Desc.Data, sizeof(wchar_t))) {
                    for (int32_t c = 0; c < item.Desc.Count - 1 && c < 200 && item.Desc.Data[c]; ++c) {
                        wchar_t ch = item.Desc.Data[c];
                        desc.push_back((ch >= 0 && ch < 128) ? static_cast<char>(ch) : '?');
                    }
                }
                if (!cmd.empty()) {
                    gameCmds.push_back({ std::move(cmd), std::move(desc) });
                }
            }
        };
        readList("AutoCompleteList");
        if (gameCmds.empty()) {
            readList("ManualAutoCompleteList");
        }
        Logger::Info("Loaded %zu predefined commands from game UConsole", gameCmds.size());
        ConsoleOverlay::SetGameCommands(std::move(gameCmds));
    }

    const int32_t interactionsOff = UE3::Engine::FindPropertyOffset(viewport->Class, "GlobalInteractions");
    bool alreadyRegistered = false;
    int32_t beforeCount = -1;
    if (interactionsOff >= 0) {
        auto* interactions = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
            reinterpret_cast<uint8_t*>(viewport) + interactionsOff
        );
        if (interactions->IsValid()) {
            beforeCount = interactions->Num();
            for (int32_t i = 0; i < interactions->Num(); ++i) {
                if ((*interactions)[i] == console) {
                    alreadyRegistered = true;
                    break;
                }
            }
        }
    }

    if (!alreadyRegistered) {
        UE3::UFunction* insertFn = UE3::Engine::FindFunction(viewport->Class, "InsertInteraction");
        if (insertFn) {
            struct InsertInteractionParms {
                UE3::UObject* NewInteraction;
                int32_t InIndex;
                int32_t ReturnValue;
            };
            InsertInteractionParms parms{ console, 0, -1 };
            origPE(viewport, insertFn, &parms, nullptr);

            int32_t afterCount = -1;
            if (interactionsOff >= 0) {
                auto* interactions = reinterpret_cast<UE3::TArray<UE3::UObject*>*>(
                    reinterpret_cast<uint8_t*>(viewport) + interactionsOff
                );
                if (interactions->IsValid()) {
                    afterCount = interactions->Num();
                }
            }
            Logger::Info("GameThread InsertInteraction returned index=%d (GlobalInteractions: %d -> %d)",
                         parms.ReturnValue, beforeCount, afterCount);
        }
    }

    s_FnPostRender = UE3::Engine::FindFunction(viewport->Class, "PostRender");
    s_FnViewportConsoleCommand = UE3::Engine::FindFunction(viewport->Class, "ConsoleCommand");
    s_FnPostRenderConsole = UE3::Engine::FindFunction(console->Class, "PostRender_Console");
    s_FnConsoleCommand = UE3::Engine::FindFunction(console->Class, "ConsoleCommand");
    s_FnStartTyping = UE3::Engine::FindFunction(console->Class, "StartTyping");

    Logger::Info("Functions: PostRender=%s, PostRender_Console=%s, Console.ConsoleCommand=%s, Viewport.ConsoleCommand=%s, StartTyping=%s",
                 s_FnPostRender ? "YES" : "NO",
                 s_FnPostRenderConsole ? "YES" : "NO",
                 s_FnConsoleCommand ? "YES" : "NO",
                 s_FnViewportConsoleCommand ? "YES" : "NO",
                 s_FnStartTyping ? "YES" : "NO");

    return true;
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

void ConsoleUnlocker::ExecuteCommandOnGameThread(void* viewportObj, const std::wstring& cmd) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE || cmd.empty()) {
        return;
    }

    std::wstring mutableCmd = cmd;
    while (!mutableCmd.empty() && (mutableCmd.front() == L' ' || mutableCmd.front() == L'\t')) {
        mutableCmd.erase(mutableCmd.begin());
    }
    while (!mutableCmd.empty() && (mutableCmd.back() == L' ' || mutableCmd.back() == L'\t')) {
        mutableCmd.pop_back();
    }

    UE3::FString fcmd(mutableCmd.c_str());

    if (viewportObj && s_FnViewportConsoleCommand) {
        struct ViewportConsoleCmdParms {
            UE3::FString Command;
            UE3::FString ReturnValue;
        };
        ViewportConsoleCmdParms parms{};
        parms.Command = fcmd;
        origPE(static_cast<UE3::UObject*>(viewportObj), static_cast<UE3::UFunction*>(s_FnViewportConsoleCommand), &parms, nullptr);
        if (parms.ReturnValue.Data && parms.ReturnValue.Count > 1 && Memory::IsReadable(parms.ReturnValue.Data, sizeof(wchar_t))) {
            std::wstring ret(parms.ReturnValue.Data);
            Logger::Info("Executed: %ls -> %ls", cmd.c_str(), ret.c_str());
            ConsoleOverlay::AddOutputLine(ret);
        } else {
            Logger::Info("Executed: %ls", cmd.c_str());
        }
        return;
    }

    if (s_ConsoleObj && s_FnConsoleCommand) {
        struct ConsoleCmdParms {
            UE3::FString Command;
        };
        ConsoleCmdParms parms{};
        parms.Command = fcmd;
        origPE(static_cast<UE3::UObject*>(s_ConsoleObj), static_cast<UE3::UFunction*>(s_FnConsoleCommand), &parms, nullptr);
        Logger::Info("Executed (UConsole): %ls", cmd.c_str());
        return;
    }

    Logger::Warn("No ConsoleCommand function available to run: %ls", cmd.c_str());
}

void ConsoleUnlocker::HookedProcessEvent(void* obj, void* func, void* parms, void* result) {
    auto origPE = reinterpret_cast<UE3::ProcessEventFn>(s_OriginalProcessEvent);
    if (!origPE) {
        return;
    }

    if (s_InHook.exchange(true)) {
        origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);
        return;
    }

    if (!s_UnlockDone.load()) {
        if (UnlockOnGameThread(obj)) {
            s_UnlockDone.store(true);
            Logger::Info("UE3 Console ready! Press F8 in-game OR type commands directly here.");
        }
    }

    const int openMode = s_PendingOpenMode.exchange(0);
    if (openMode != 0 && s_ConsoleObj) {
        if (openMode == 1 && s_FnStartTyping) {
            wchar_t emptyStr[] = L"";
            struct StartTypingParms {
                UE3::FString Text;
            };
            StartTypingParms p{};
            p.Text = UE3::FString(emptyStr);
            origPE(static_cast<UE3::UObject*>(s_ConsoleObj), static_cast<UE3::UFunction*>(s_FnStartTyping), &p, nullptr);
            Logger::Info("Triggered UConsole::StartTyping()");
        }
    }

    for (;;) {
        std::wstring cmd;
        {
            std::lock_guard<std::mutex> lock(s_CmdMutex);
            if (s_PendingCommands.empty()) {
                break;
            }
            cmd = std::move(s_PendingCommands.front());
            s_PendingCommands.pop();
        }
        ExecuteCommandOnGameThread(obj, cmd);
    }

    origPE(static_cast<UE3::UObject*>(obj), static_cast<UE3::UFunction*>(func), parms, result);

    s_InHook.store(false);
}

DWORD WINAPI ConsoleUnlocker::StdinThread(LPVOID) {
    char line[512];
    while (s_Running.load()) {
        if (!fgets(line, sizeof(line), stdin)) {
            Sleep(100);
            continue;
        }
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
            line[--len] = '\0';
        }
        if (len == 0) {
            continue;
        }
        std::wstring wcmd;
        wcmd.reserve(len);
        for (size_t i = 0; i < len; ++i) {
            wcmd.push_back(static_cast<wchar_t>(static_cast<unsigned char>(line[i])));
        }
        QueueCommand(wcmd);
    }
    return 0;
}

DWORD WINAPI ConsoleUnlocker::WorkerThread(LPVOID) {
    Logger::Info("NihonClient worker started");
    PatchNetworkEncryptionChecks();
    s_Config = LoadConfig(s_SelfModule);
    Logger::Info("Configured keys: ConsoleKey=%ls, TypeKey=%ls",
                 s_Config.ConsoleKey.c_str(), s_Config.TypeKey.c_str());

    while (s_Running.load() && !s_UnlockDone.load()) {
        if (UE3::Engine::Init()) {
            UE3::UObject* viewport = UE3::Engine::FindLiveInstanceOfClass("GameViewportClient_TA");
            if (!viewport) {
                viewport = UE3::Engine::FindLiveInstanceOfClass("GameViewportClient");
            }
            if (viewport && InstallViewportHook(viewport)) {
                break;
            }
        }
        Sleep(500);
    }

    while (s_Running.load()) {
        if (s_UnlockDone.load()) {
            if (ConsoleOverlay::InstallDX11Hook()) {
                break;
            }
        }
        Sleep(500);
    }

    Logger::Info("NihonClient worker stopped");
    return 0;
}

}

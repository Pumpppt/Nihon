#pragma once

#include <Windows.h>
#include <atomic>
#include <mutex>
#include <queue>
#include <string>

namespace NihonConsole {

struct ConsoleConfig {
    std::wstring ConsoleKey = L"F8";
    std::wstring TypeKey = L"F1";
};

class ConsoleUnlocker {
public:
    static void Start(HMODULE selfModule);
    static void Stop();
    static void QueueCommand(const std::wstring& cmd);

private:
    static DWORD WINAPI WorkerThread(LPVOID param);
    static DWORD WINAPI StdinThread(LPVOID param);
    static ConsoleConfig LoadConfig(HMODULE selfModule);
    static bool InstallViewportHook(void* viewportObj);
    static void RemoveViewportHook();
    static void HookedProcessEvent(void* obj, void* func, void* parms, void* result);
    static bool UnlockOnGameThread(void* viewportObj);
    static void ExecuteCommandOnGameThread(void* viewportObj, const std::wstring& cmd);
    static void ApplyKeys(void* consoleObj, const ConsoleConfig& cfg);

    static inline HMODULE s_SelfModule = nullptr;
    static inline HANDLE s_Thread = nullptr;
    static inline HANDLE s_StdinThread = nullptr;
    static inline std::atomic<bool> s_Running{ false };
    static inline std::atomic<bool> s_UnlockDone{ false };
    static inline std::atomic<bool> s_InHook{ false };
    static inline ConsoleConfig s_Config{};

    static inline void** s_HookedSlot = nullptr;
    static inline void* s_OriginalProcessEvent = nullptr;
    static inline void* s_ConsoleObj = nullptr;
    static inline void* s_ViewportObj = nullptr;
    static inline void* s_FnPostRender = nullptr;
    static inline void* s_FnPostRenderConsole = nullptr;
    static inline void* s_FnConsoleCommand = nullptr;
    static inline void* s_FnViewportConsoleCommand = nullptr;
    static inline void* s_FnStartTyping = nullptr;

    static inline std::mutex s_CmdMutex;
    static inline std::queue<std::wstring> s_PendingCommands;
    static inline std::atomic<int> s_PendingOpenMode{ 0 };
};

}

#pragma once

#include <Windows.h>
#include <atomic>
#include <queue>
#include <string>

namespace NihonConsole {

struct ConsoleConfig {
    std::wstring ConsoleKey = L"F8";
    std::wstring ServerAddress = L"127.0.0.1:7777";
    int ConsoleKeyVK = VK_F8;
};

class ConsoleUnlocker {
public:
    static bool Start(HMODULE selfModule);
    static void Stop();

    static ConsoleConfig LoadConfig(HMODULE selfModule);
    static bool IsUnlocked() { return s_UnlockDone.load(); }
    static int GetToggleKeyVK() { return s_Config.ConsoleKeyVK; }

    static void QueueCommand(const std::wstring& cmd);
    static void RequestOpen(int mode);

private:
    static DWORD WINAPI WorkerThread(LPVOID param);
    static bool InstallProcessEventHook();
    static bool UnlockNativeConsoleOnGameThread();
    static void ExecuteCommandOnGameThread(const std::wstring& cmd);
    static void DispatchProcessEvent(const void* obj, void* func, void* parms);

    static inline HMODULE s_SelfModule = nullptr;
    static inline HANDLE s_WorkerThread = nullptr;
    static inline std::atomic<bool> s_Running{ false };
    static inline std::atomic<bool> s_HookInstalled{ false };
    static inline std::atomic<bool> s_UnlockDone{ false };
    static inline std::atomic<bool> s_InHook{ false };
    static inline ConsoleConfig s_Config{};

    static inline SRWLOCK s_CmdLock = SRWLOCK_INIT;
    static inline std::queue<std::wstring> s_PendingCommands;
};

} // namespace NihonConsole

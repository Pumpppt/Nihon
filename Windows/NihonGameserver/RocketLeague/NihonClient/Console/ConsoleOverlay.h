#pragma once

#include <Windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace NihonConsole {

enum class ConsoleMode : int {
    Closed = 0,
    Mini = 1,
    Full = 2
};

struct GameCommandEntry {
    std::string Command;
    std::string Desc;
};

class ConsoleOverlay {
public:
    static void Init();
    static void Shutdown();

    static bool InstallDX11Hook();
    static void RemoveDX11Hook();

    static void AddOutputLine(const std::wstring& line);
    static void SetGameCommands(std::vector<GameCommandEntry> commands);

    static ConsoleMode Mode() { return static_cast<ConsoleMode>(s_Mode.load()); }
    static void SetMode(ConsoleMode m) { s_Mode.store(static_cast<int>(m)); }

private:
    static LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static HRESULT STDMETHODCALLTYPE HookedPresent(void* pSwapChain, UINT SyncInterval, UINT Flags);
    static HRESULT STDMETHODCALLTYPE HookedResizeBuffers(void* pSwapChain, UINT BufferCount, UINT Width, UINT Height, int NewFormat, UINT SwapChainFlags);

    static bool InitImGui(void* pSwapChain);
    static void CreateRenderTarget(void* pSwapChain);
    static void CleanupRenderTarget();
    static void RenderUI();
    static std::vector<GameCommandEntry> GetSuggestions(const std::string& input);

    static inline std::atomic<int> s_Mode{ 0 };
    static inline std::atomic<bool> s_RequestFocus{ false };
    static inline HWND s_GameHwnd = nullptr;
    static inline WNDPROC s_OriginalWndProc = nullptr;

    static inline void** s_PresentSlot = nullptr;
    static inline void** s_ResizeSlot = nullptr;
    static inline void* s_OriginalPresent = nullptr;
    static inline void* s_OriginalResize = nullptr;

    static inline bool s_ImGuiReady = false;
    static inline void* s_Device = nullptr;
    static inline void* s_Context = nullptr;
    static inline void* s_RTV = nullptr;

    static inline std::mutex s_Mutex;
    static inline char s_InputBuf[512] = {};
    static inline std::vector<std::string> s_History;
    static inline int s_HistoryIdx = -1;
    static inline std::vector<std::string> s_Scrollback;
    static inline std::vector<GameCommandEntry> s_GameCommands;
};

}

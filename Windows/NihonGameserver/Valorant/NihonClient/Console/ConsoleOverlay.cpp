#include "ConsoleOverlay.h"
#include "ConsoleUnlocker.h"
#include "../Core/Logger.h"

#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace NihonConsole {

// Exact Unreal Engine 4.26 UConsole colors & layout constants
// (Engine/Source/Runtime/Engine/Private/UserInterface/Console.cpp & Engine/Config/BaseInput.ini)
namespace UE4ConsoleDefs {
    static constexpr int kMaxAutocompletionLines = 20;
    static constexpr size_t kMaxScrollbackSize = 1024;
    static constexpr size_t kMaxHistoryEntries = 50;
    static constexpr float kAutocompleteGap = 6.0f;
    static constexpr float kAutocompleteBorder = 4.0f;
    static constexpr const char* kLeadingInputText = " > ";

    // BackgroundOpacityPercentage = 85.0 -> 217/255
    static constexpr ImU32 kBackgroundColor          = IM_COL32(0, 0, 0, 217);
    static constexpr ImU32 kBorderColor              = IM_COL32(140, 140, 140, 255);
    static constexpr ImU32 kCursorColor              = IM_COL32(255, 255, 255, 255);
    static constexpr ImU32 kCursorLineColor          = IM_COL32(0, 50, 0, 255);
    static constexpr ImU32 kInputColor               = IM_COL32(230, 230, 230, 255);
    static constexpr ImU32 kHistoryColor             = IM_COL32(180, 180, 180, 255);
    static constexpr ImU32 kAutoCompleteCommandColor = IM_COL32(144, 109, 185, 255);
    static constexpr ImU32 kAutoCompleteCVarColor    = IM_COL32(86, 158, 86, 255);
    static constexpr ImU32 kAutoCompleteFadedColor   = IM_COL32(100, 100, 100, 255);
    static constexpr ImU32 kScrollbackTextColor      = IM_COL32(255, 255, 255, 255);
    static constexpr ImU32 kShadowColor              = IM_COL32(0, 0, 0, 255);
}

static std::string GetClipboardUtf8() {
    if (!OpenClipboard(nullptr)) return {};
    std::string out;
    if (HANDLE hData = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* wtext = static_cast<const wchar_t*>(GlobalLock(hData))) {
            int len = WideCharToMultiByte(CP_UTF8, 0, wtext, -1, nullptr, 0, nullptr, nullptr);
            if (len > 1) {
                out.resize(static_cast<size_t>(len - 1));
                WideCharToMultiByte(CP_UTF8, 0, wtext, -1, out.data(), len - 1, nullptr, nullptr);
            }
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return out;
}

static void SetClipboardUtf8(const std::string& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (wlen >= 0) {
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(wlen + 1) * sizeof(wchar_t));
        if (hg) {
            if (auto* dst = static_cast<wchar_t*>(GlobalLock(hg))) {
                if (wlen > 0) {
                    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), dst, wlen);
                }
                dst[wlen] = L'\0';
                GlobalUnlock(hg);
                SetClipboardData(CF_UNICODETEXT, hg);
            } else {
                GlobalFree(hg);
            }
        }
    }
    CloseClipboard();
}

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

static std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), out.data(), len);
    return out;
}

void ConsoleOverlay::Init() {
    std::lock_guard<std::mutex> lock(s_Mutex);
    s_Scrollback.clear();
    s_TypedStr.clear();
    s_TypedStrPos = 0;
    s_PrecompletedInputLine.clear();
    s_LastAutoCompletedCommand.clear();
    s_AutoComplete.clear();
    s_AutoCompleteLocked = false;
    s_CaptureKeyInput = false;
    s_AutoCompleteIndex = 0;
    s_AutoCompleteCursor = 0;
    s_SBPos = 0;
}

void ConsoleOverlay::Shutdown() {
    RemoveDX11Hook();
    if (s_GameHwnd && s_OriginalWndProc && IsWindow(s_GameHwnd)) {
        SetWindowLongPtrW(s_GameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(s_OriginalWndProc));
    }
    s_OriginalWndProc = nullptr;
    s_GameHwnd = nullptr;

    if (s_ImGuiReady) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        s_ImGuiReady = false;
    }
    CleanupRenderTarget();
    if (s_Context) {
        static_cast<ID3D11DeviceContext*>(s_Context)->Release();
        s_Context = nullptr;
    }
    if (s_Device) {
        static_cast<ID3D11Device*>(s_Device)->Release();
        s_Device = nullptr;
    }
}

bool ConsoleOverlay::InstallDX11Hook() {
    if (s_PresentSlot) {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NihonClientDummyDX11";
    RegisterClassExW(&wc);

    HWND dummyHwnd = CreateWindowExW(
        0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr
    );
    if (!dummyHwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummyHwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummySwapChain = nullptr;
    ID3D11Device* dummyDevice = nullptr;
    ID3D11DeviceContext* dummyContext = nullptr;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        &featureLevel, 1, D3D11_SDK_VERSION,
        &sd, &dummySwapChain, &dummyDevice, nullptr, &dummyContext
    );

    if (FAILED(hr) || !dummySwapChain) {
        DestroyWindow(dummyHwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        Logger::Warn("D3D11CreateDeviceAndSwapChain dummy failed (hr=0x%08X)", static_cast<unsigned int>(hr));
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(dummySwapChain);
    void** presentSlot = &vtable[8];
    void** resizeSlot = &vtable[13];

    dummySwapChain->Release();
    if (dummyContext) dummyContext->Release();
    if (dummyDevice) dummyDevice->Release();
    DestroyWindow(dummyHwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    DWORD oldProt = 0;
    if (!VirtualProtect(presentSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        Logger::Error("VirtualProtect failed on DXGI Present vtable[8]");
        return false;
    }
    s_OriginalPresent = *presentSlot;
    *presentSlot = reinterpret_cast<void*>(&ConsoleOverlay::HookedPresent);
    s_PresentSlot = presentSlot;
    DWORD tmp = 0;
    VirtualProtect(presentSlot, sizeof(void*), oldProt, &tmp);

    if (VirtualProtect(resizeSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        s_OriginalResize = *resizeSlot;
        *resizeSlot = reinterpret_cast<void*>(&ConsoleOverlay::HookedResizeBuffers);
        s_ResizeSlot = resizeSlot;
        VirtualProtect(resizeSlot, sizeof(void*), oldProt, &tmp);
    }

    Logger::Info("Installed DX11 Present/ResizeBuffers hook for ImGui overlay");
    return true;
}

void ConsoleOverlay::RemoveDX11Hook() {
    if (s_PresentSlot && s_OriginalPresent) {
        DWORD oldProt = 0;
        if (VirtualProtect(s_PresentSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            *s_PresentSlot = s_OriginalPresent;
            DWORD tmp = 0;
            VirtualProtect(s_PresentSlot, sizeof(void*), oldProt, &tmp);
        }
        s_PresentSlot = nullptr;
    }
    if (s_ResizeSlot && s_OriginalResize) {
        DWORD oldProt = 0;
        if (VirtualProtect(s_ResizeSlot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            *s_ResizeSlot = s_OriginalResize;
            DWORD tmp = 0;
            VirtualProtect(s_ResizeSlot, sizeof(void*), oldProt, &tmp);
        }
        s_ResizeSlot = nullptr;
    }
}

void ConsoleOverlay::AddOutputLine(const std::wstring& line) {
    const std::string utf8 = WideToUtf8(line);
    std::lock_guard<std::mutex> lock(s_Mutex);
    size_t start = 0;
    while (start <= utf8.size()) {
        size_t nl = utf8.find('\n', start);
        std::string part = (nl == std::string::npos) ? utf8.substr(start) : utf8.substr(start, nl - start);
        if (!part.empty() && part.back() == '\r') {
            part.pop_back();
        }
        if (!part.empty()) {
            s_Scrollback.push_back(std::move(part));
            if (s_Scrollback.size() > UE4ConsoleDefs::kMaxScrollbackSize) {
                s_Scrollback.erase(s_Scrollback.begin());
            }
        }
        if (nl == std::string::npos) {
            break;
        }
        start = nl + 1;
    }
}

void ConsoleOverlay::SetGameCommands(std::vector<GameCommandEntry> commands) {
    std::lock_guard<std::mutex> lock(s_Mutex);
    s_GameCommands = std::move(commands);
}

void ConsoleOverlay::UpdatePrecompletedInputLineLocked() {
    if (!s_AutoComplete.empty()) {
        int idx = s_AutoCompleteIndex + (s_AutoCompleteCursor >= 0 ? s_AutoCompleteCursor : 0);
        idx = std::clamp(idx, 0, static_cast<int>(s_AutoComplete.size()) - 1);
        s_PrecompletedInputLine = s_AutoComplete[static_cast<size_t>(idx)].Command;
    } else {
        s_PrecompletedInputLine.clear();
    }
}

void ConsoleOverlay::UpdateCompleteIndicesLocked() {
    if (s_AutoCompleteLocked) {
        return;
    }
    s_AutoCompleteIndex = 0;
    s_AutoCompleteCursor = 0;
    s_AutoComplete.clear();

    if (s_TypedStr.empty()) {
        s_PrecompletedInputLine.clear();
        return;
    }

    std::string low = s_TypedStr;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Prefix matches first, then substring matches (matches UE 4.26 UConsole::UpdateCompleteIndices)
    std::vector<GameCommandEntry> prefixMatches;
    std::vector<GameCommandEntry> subMatches;
    for (const auto& entry : s_GameCommands) {
        std::string clow = entry.Command;
        std::transform(clow.begin(), clow.end(), clow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (clow.rfind(low, 0) == 0) {
            prefixMatches.push_back(entry);
        } else if (clow.find(low) != std::string::npos) {
            subMatches.push_back(entry);
        }
    }
    s_AutoComplete.reserve(prefixMatches.size() + subMatches.size());
    for (auto& e : prefixMatches) s_AutoComplete.push_back(std::move(e));
    for (auto& e : subMatches) s_AutoComplete.push_back(std::move(e));

    UpdatePrecompletedInputLineLocked();
}

void ConsoleOverlay::SetAutoCompleteFromHistoryLocked() {
    s_AutoCompleteIndex = 0;
    s_AutoCompleteCursor = 0;
    s_AutoComplete.clear();
    for (int i = static_cast<int>(s_History.size()) - 1; i >= 0; --i) {
        GameCommandEntry item{};
        item.Command = s_History[static_cast<size_t>(i)];
        item.Desc = ">";
        item.IsHistory = true;
        s_AutoComplete.push_back(std::move(item));
    }
}

void ConsoleOverlay::SetInputLineFromAutoCompleteLocked() {
    if (!s_AutoComplete.empty()) {
        int idx = s_AutoCompleteIndex + (s_AutoCompleteCursor >= 0 ? s_AutoCompleteCursor : 0);
        idx = std::clamp(idx, 0, static_cast<int>(s_AutoComplete.size()) - 1);
        const auto& cmd = s_AutoComplete[static_cast<size_t>(idx)];
        s_TypedStr = cmd.Command;
        s_TypedStrPos = static_cast<int>(s_TypedStr.size());
        s_AutoCompleteLocked = true;
        s_PrecompletedInputLine = cmd.Command;
        s_LastAutoCompletedCommand = cmd.Command;
    }
}

void ConsoleOverlay::DecrementAutoCompleteCursorLocked() {
    const int num = static_cast<int>(s_AutoComplete.size());
    if (num <= 0) return;
    if (s_AutoCompleteCursor > 0) {
        --s_AutoCompleteCursor;
    } else if (s_AutoCompleteIndex > 0) {
        --s_AutoCompleteIndex;
        s_AutoCompleteLocked = false;
    } else {
        s_AutoCompleteIndex = (std::max)(0, num - UE4ConsoleDefs::kMaxAutocompletionLines - 1);
        if (num <= UE4ConsoleDefs::kMaxAutocompletionLines) {
            s_AutoCompleteCursor = num + s_AutoCompleteCursor - 1;
        } else {
            ++s_AutoCompleteIndex;
            s_AutoCompleteCursor = UE4ConsoleDefs::kMaxAutocompletionLines + s_AutoCompleteCursor - 1;
        }
        s_AutoCompleteLocked = false;
    }
}

void ConsoleOverlay::IncrementAutoCompleteCursorLocked() {
    const int num = static_cast<int>(s_AutoComplete.size());
    if (num <= 0) return;
    if (s_AutoCompleteCursor + 1 < (std::min)(UE4ConsoleDefs::kMaxAutocompletionLines, num)) {
        ++s_AutoCompleteCursor;
    } else {
        const int scrollRegionSize = num - UE4ConsoleDefs::kMaxAutocompletionLines;
        if (s_AutoCompleteIndex < scrollRegionSize) {
            ++s_AutoCompleteIndex;
        } else {
            s_AutoCompleteIndex = 0;
            s_AutoCompleteCursor = 0;
        }
    }
}

void ConsoleOverlay::AppendInputTextLocked(const std::string& text) {
    bool modified = false;
    for (unsigned char ch : text) {
        if (ch >= 0x20 && ch < 0x7F) {
            s_TypedStr.insert(s_TypedStr.begin() + s_TypedStrPos, static_cast<char>(ch));
            ++s_TypedStrPos;
            modified = true;
        }
    }
    if (modified) {
        s_AutoCompleteLocked = false;
        UpdateCompleteIndicesLocked();
        UpdatePrecompletedInputLineLocked();
    }
}

void ConsoleOverlay::ExecuteCurrentInputLocked() {
    if (s_TypedStr.empty()) {
        SetMode(ConsoleMode::Closed);
        s_PrecompletedInputLine.clear();
        s_LastAutoCompletedCommand.clear();
        return;
    }

    std::string cmd = s_TypedStr;
    s_TypedStr.clear();
    s_TypedStrPos = 0;
    s_AutoCompleteLocked = false;
    s_PrecompletedInputLine.clear();
    s_LastAutoCompletedCommand.clear();
    s_AutoComplete.clear();
    s_AutoCompleteIndex = 0;
    s_AutoCompleteCursor = 0;

    // Normalize history (avoid consecutive duplicate)
    if (s_History.empty() || s_History.back() != cmd) {
        s_History.push_back(cmd);
        if (s_History.size() > UE4ConsoleDefs::kMaxHistoryEntries) {
            s_History.erase(s_History.begin());
        }
    }

    if (_stricmp(cmd.c_str(), "clear") == 0) {
        s_Scrollback.clear();
        s_SBPos = 0;
    } else {
        s_Scrollback.push_back(">>> " + cmd + " <<<");
        if (s_Scrollback.size() > UE4ConsoleDefs::kMaxScrollbackSize) {
            s_Scrollback.erase(s_Scrollback.begin());
        }
        s_SBPos = 0;
        ConsoleUnlocker::QueueCommand(Utf8ToWide(cmd));
    }

    // Exact UE 4.26 behavior: close after each command when in Typing (Mini) mode, stay open in Open (Full) mode
    if (Mode() == ConsoleMode::Mini) {
        SetMode(ConsoleMode::Closed);
    }
}

void ConsoleOverlay::CreateRenderTarget(void* pSwapChain) {
    if (!pSwapChain || !s_Device || s_RTV) {
        return;
    }
    auto* sc = static_cast<IDXGISwapChain*>(pSwapChain);
    auto* dev = static_cast<ID3D11Device*>(s_Device);
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) && backBuffer) {
        ID3D11RenderTargetView* rtv = nullptr;
        if (SUCCEEDED(dev->CreateRenderTargetView(backBuffer, nullptr, &rtv))) {
            s_RTV = rtv;
        }
        backBuffer->Release();
    }
}

void ConsoleOverlay::CleanupRenderTarget() {
    if (s_RTV) {
        static_cast<ID3D11RenderTargetView*>(s_RTV)->Release();
        s_RTV = nullptr;
    }
}

bool ConsoleOverlay::InitImGui(void* pSwapChain) {
    if (s_ImGuiReady) {
        return true;
    }
    auto* sc = static_cast<IDXGISwapChain*>(pSwapChain);
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev))) || !dev) {
        return false;
    }
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        dev->Release();
        return false;
    }

    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    s_GameHwnd = desc.OutputWindow;
    s_Device = dev;
    s_Context = ctx;

    CreateRenderTarget(pSwapChain);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    // Load a crisp UE4-like console font (Roboto/Segoe UI/Consolas fallback)
    if (!io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisb.ttf", 15.0f)) {
        if (!io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 15.0f)) {
            io.Fonts->AddFontDefault();
        }
    }

    ImGui_ImplWin32_Init(s_GameHwnd);
    ImGui_ImplDX11_Init(dev, ctx);

    if (s_GameHwnd && !s_OriginalWndProc) {
        s_OriginalWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(s_GameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ConsoleOverlay::HookedWndProc))
        );
        Logger::Info("ImGui DX11 initialized on HWND=0x%llX (UE4.26 UConsole UCanvas UI)",
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(s_GameHwnd)));
    }

    s_ImGuiReady = true;
    return true;
}

LRESULT CALLBACK ConsoleOverlay::HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const ConsoleMode mode = Mode();
    const bool bCtrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool bShift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool bAlt = (GetKeyState(VK_MENU) & 0x8000) != 0;

    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        // Cycle console states: Closed -> Typing (Mini) -> Open (Full) -> Closed (exact UE 4.26)
        if (wParam == VK_F8 && !bCtrl && !bShift && !bAlt) {
            std::lock_guard<std::mutex> lock(s_Mutex);
            if (mode == ConsoleMode::Closed) {
                SetMode(ConsoleMode::Mini);
                s_CaptureKeyInput = true;
            } else if (mode == ConsoleMode::Mini) {
                SetMode(ConsoleMode::Full);
                s_SBPos = 0;
                s_CaptureKeyInput = true;
            } else {
                SetMode(ConsoleMode::Closed);
                s_AutoCompleteLocked = false;
                s_CaptureKeyInput = true;
            }
            return 0;
        }
    }

    if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
        if (wParam == VK_F8) {
            return 0;
        }
    }

    if (mode == ConsoleMode::Closed) {
        return CallWindowProcW(s_OriginalWndProc, hWnd, msg, wParam, lParam);
    }

    if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (wParam == VK_ESCAPE) {
            if (!s_TypedStr.empty()) {
                s_TypedStr.clear();
                s_TypedStrPos = 0;
                s_AutoCompleteIndex = 0;
                s_AutoCompleteCursor = 0;
                s_PrecompletedInputLine.clear();
                s_LastAutoCompletedCommand.clear();
                s_AutoComplete.clear();
                s_AutoCompleteLocked = false;
            } else {
                SetMode(ConsoleMode::Closed);
            }
            return 0;
        }
        if (wParam == VK_RETURN) {
            ExecuteCurrentInputLocked();
            return 0;
        }
        return 0;
    }

    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        std::lock_guard<std::mutex> lock(s_Mutex);
        s_CaptureKeyInput = false;

        if (bCtrl) {
            if (wParam == 'C') {
                if (!s_TypedStr.empty()) SetClipboardUtf8(s_TypedStr);
                return 0;
            }
            if (wParam == 'V') {
                AppendInputTextLocked(GetClipboardUtf8());
                return 0;
            }
            if (wParam == 'X') {
                if (!s_TypedStr.empty()) {
                    SetClipboardUtf8(s_TypedStr);
                    s_TypedStr.clear();
                    s_TypedStrPos = 0;
                    s_AutoCompleteLocked = false;
                    UpdateCompleteIndicesLocked();
                }
                return 0;
            }
        }

        if (wParam == VK_UP || (wParam == VK_TAB && bShift)) {
            if (!bCtrl) {
                if (!s_AutoComplete.empty()) {
                    if (wParam == VK_TAB) s_CaptureKeyInput = true;
                    // Default bOrderTopToBottom == false in UE 4.26 -> Up increments cursor (moves visually up)
                    IncrementAutoCompleteCursorLocked();
                } else {
                    SetAutoCompleteFromHistoryLocked();
                }
                SetInputLineFromAutoCompleteLocked();
            }
            return 0;
        }
        if (wParam == VK_DOWN || (wParam == VK_TAB && !bShift)) {
            if (!bCtrl) {
                if (!s_AutoComplete.empty()) {
                    bool bScroll = s_AutoComplete.size() > 1;
                    if (wParam == VK_TAB) {
                        s_CaptureKeyInput = true;
                        bScroll = bScroll && (s_LastAutoCompletedCommand == s_TypedStr);
                    }
                    if (bScroll) {
                        DecrementAutoCompleteCursorLocked();
                    }
                } else {
                    SetAutoCompleteFromHistoryLocked();
                }
                SetInputLineFromAutoCompleteLocked();
            }
            return 0;
        }
        if (wParam == VK_BACK) {
            if (s_TypedStrPos > 0) {
                s_TypedStr.erase(static_cast<size_t>(s_TypedStrPos - 1), 1);
                --s_TypedStrPos;
                s_AutoCompleteLocked = false;
                UpdateCompleteIndicesLocked();
                UpdatePrecompletedInputLineLocked();
            }
            return 0;
        }
        if (wParam == VK_DELETE) {
            if (s_TypedStrPos < static_cast<int>(s_TypedStr.size())) {
                s_TypedStr.erase(static_cast<size_t>(s_TypedStrPos), 1);
                s_AutoCompleteLocked = false;
                UpdateCompleteIndicesLocked();
                UpdatePrecompletedInputLineLocked();
            }
            return 0;
        }
        if (wParam == VK_LEFT) {
            if (bCtrl) {
                int searchFrom = (std::max)(0, s_TypedStrPos - 1);
                size_t dotPos = s_TypedStr.rfind('.', static_cast<size_t>(searchFrom));
                size_t spcPos = s_TypedStr.rfind(' ', static_cast<size_t>(searchFrom));
                int newPos = 0;
                if (dotPos != std::string::npos) newPos = (std::max)(newPos, static_cast<int>(dotPos));
                if (spcPos != std::string::npos) newPos = (std::max)(newPos, static_cast<int>(spcPos));
                s_TypedStrPos = newPos;
            } else {
                s_TypedStrPos = (std::max)(0, s_TypedStrPos - 1);
            }
            return 0;
        }
        if (wParam == VK_RIGHT) {
            if (bCtrl) {
                size_t dotPos = s_TypedStr.find('.', static_cast<size_t>(s_TypedStrPos + 1));
                size_t spcPos = s_TypedStr.find(' ', static_cast<size_t>(s_TypedStrPos + 1));
                size_t newPos = (std::min)(dotPos, spcPos);
                if (newPos == std::string::npos) newPos = s_TypedStr.size();
                s_TypedStrPos = (std::min)(static_cast<int>(s_TypedStr.size()), static_cast<int>(newPos));
            } else {
                s_TypedStrPos = (std::min)(static_cast<int>(s_TypedStr.size()), s_TypedStrPos + 1);
            }
            return 0;
        }
        if (wParam == VK_HOME) {
            s_TypedStrPos = 0;
            return 0;
        }
        if (wParam == VK_END) {
            s_TypedStrPos = static_cast<int>(s_TypedStr.size());
            return 0;
        }
        if (mode == ConsoleMode::Full) {
            if (wParam == VK_PRIOR) { // PageUp
                const int maxPos = (std::max)(0, static_cast<int>(s_Scrollback.size()) - 1);
                s_SBPos = (std::min)(maxPos, s_SBPos + (bCtrl ? 5 : 1));
                return 0;
            }
            if (wParam == VK_NEXT) { // PageDown
                s_SBPos = (std::max)(0, s_SBPos - (bCtrl ? 5 : 1));
                return 0;
            }
        }
        return 0;
    }

    if (msg == WM_CHAR) {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (!s_CaptureKeyInput && !bCtrl) {
            wchar_t wc = static_cast<wchar_t>(wParam);
            if (wc >= 0x20 && wc < 0x7F) {
                std::string s(1, static_cast<char>(wc));
                AppendInputTextLocked(s);
            }
        }
        return 0;
    }

    if (msg == WM_MOUSEWHEEL) {
        if (mode == ConsoleMode::Full) {
            std::lock_guard<std::mutex> lock(s_Mutex);
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int step = bCtrl ? 5 : 1;
            const int maxPos = (std::max)(0, static_cast<int>(s_Scrollback.size()) - 1);
            if (delta > 0) {
                s_SBPos = (std::min)(maxPos, s_SBPos + step);
            } else if (delta < 0) {
                s_SBPos = (std::max)(0, s_SBPos - step);
            }
        }
        return 0;
    }

    return CallWindowProcW(s_OriginalWndProc, hWnd, msg, wParam, lParam);
}

static void DrawShadowText(ImDrawList* dl, ImFont* font, float fontSize, ImVec2 pos, ImU32 color, const std::string& text) {
    if (text.empty()) return;
    dl->AddText(font, fontSize, ImVec2(pos.x + 1.0f, pos.y + 1.0f), UE4ConsoleDefs::kShadowColor, text.c_str());
    dl->AddText(font, fontSize, pos, color, text.c_str());
}

void ConsoleOverlay::RenderInputLine(float leftPos, float userInputLineY, float clipX, float /*clipY*/) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();

    std::string typedStr;
    int typedStrPos = 0;
    std::string precompleted;
    std::vector<GameCommandEntry> autoComplete;
    int acIndex = 0;
    int acCursor = 0;
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        typedStr = s_TypedStr;
        typedStrPos = std::clamp(s_TypedStrPos, 0, static_cast<int>(s_TypedStr.size()));
        precompleted = s_PrecompletedInputLine;
        autoComplete = s_AutoComplete;
        acIndex = s_AutoCompleteIndex;
        acCursor = s_AutoCompleteCursor;
    }

    const std::string typedInputText = std::string(UE4ConsoleDefs::kLeadingInputText) + typedStr;
    std::string precompletedRemainder;
    if (precompleted.size() > typedStr.size()) {
        std::string pLow = precompleted.substr(0, typedStr.size());
        std::string tLow = typedStr;
        std::transform(pLow.begin(), pLow.end(), pLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(tLow.begin(), tLow.end(), tLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (pLow == tLow) {
            precompletedRemainder = precompleted.substr(typedStr.size());
        }
    }

    const ImVec2 typedSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, typedInputText.c_str());
    const float xl = typedSize.x;
    const float yl = (std::max)(typedSize.y, fontSize);

    // 1. Background tile (exact UE 4.26: (LeftPos, UserInputLinePos.Y - 6 - yl), size (ClipX, yl + 6))
    const float barTop = std::floor(userInputLineY - 6.0f - yl);
    const float barBot = std::floor(userInputLineY);
    dl->AddRectFilled(ImVec2(leftPos, barTop), ImVec2(leftPos + clipX, barBot), UE4ConsoleDefs::kBackgroundColor);

    // 2. Top 2px separator line (exact UE 4.26 BorderColor RGB(140,140,140))
    dl->AddRectFilled(ImVec2(leftPos, barTop), ImVec2(leftPos + clipX, barTop + 2.0f), UE4ConsoleDefs::kBorderColor);

    // 3. Currently typed string (" > " + TypedStr) with black drop shadow
    const float textY = std::floor(userInputLineY - 3.0f - yl);
    DrawShadowText(dl, font, fontSize, ImVec2(leftPos, textY), UE4ConsoleDefs::kInputColor, typedInputText);

    // 4. Precompleted ghost remainder in AutoCompleteFadedColor RGB(100,100,100)
    if (!precompletedRemainder.empty()) {
        DrawShadowText(dl, font, fontSize, ImVec2(leftPos + xl, textY), UE4ConsoleDefs::kAutoCompleteFadedColor, precompletedRemainder);
    }

    // 5. Autocomplete box (exact UE 4.26 PostRender_InputLine)
    if (!autoComplete.empty()) {
        int startIdx = acIndex;
        if (startIdx < 0) {
            startIdx = (std::max)(0, static_cast<int>(autoComplete.size()) + startIdx);
        }

        const float leadW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, UE4ConsoleDefs::kLeadingInputText).x;
        float y = std::floor(userInputLineY - 6.0f - (yl * 2.0f));

        std::vector<GameCommandEntry> elements;
        const int totalCount = static_cast<int>(autoComplete.size());
        const int visibleCount = (std::min)(UE4ConsoleDefs::kMaxAutocompletionLines, (std::max)(0, totalCount - startIdx));
        elements.reserve(static_cast<size_t>(visibleCount + 1));

        float maxLeftWidth = 0.0f;
        float maxRightWidth = 0.0f;
        for (int i = 0; i < visibleCount; ++i) {
            const auto& cmd = autoComplete[static_cast<size_t>(startIdx + i)];
            elements.push_back(cmd);

            const std::string& leftStr = cmd.IsHistory ? cmd.Desc : cmd.Command;
            const std::string& rightStr = cmd.IsHistory ? cmd.Command : cmd.Desc;
            maxLeftWidth = (std::max)(maxLeftWidth, font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, leftStr.c_str()).x);
            if (!rightStr.empty()) {
                maxRightWidth = (std::max)(maxRightWidth, UE4ConsoleDefs::kAutocompleteGap + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, rightStr.c_str()).x);
            }
        }

        const bool hasMoreMatches = (totalCount > UE4ConsoleDefs::kMaxAutocompletionLines);
        if (hasMoreMatches) {
            GameCommandEntry more{};
            char buf[64];
            sprintf_s(buf, "[%d more matches]", totalCount - UE4ConsoleDefs::kMaxAutocompletionLines);
            more.Command = buf;
            more.Desc.clear();
            maxLeftWidth = (std::max)(maxLeftWidth, font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, more.Command.c_str()).x);
            elements.push_back(std::move(more));
        }

        const float maxWidth = maxLeftWidth + maxRightWidth;
        const float boxHeight = static_cast<float>(elements.size()) * yl;
        const float border = UE4ConsoleDefs::kAutocompleteBorder;

        const ImVec2 boxMin(std::floor(leftPos + leadW - border), std::floor(y + yl - boxHeight - border));
        const ImVec2 boxMax(std::floor(boxMin.x + maxWidth + 2.0f * border), std::floor(boxMin.y + boxHeight + 2.0f * border));

        // Dark translucent inner fill + opaque 1px BorderColor outline
        dl->AddRectFilled(boxMin, boxMax, UE4ConsoleDefs::kBackgroundColor);
        dl->AddRect(boxMin, boxMax, UE4ConsoleDefs::kBorderColor, 0.0f, 0, 1.0f);

        // Draw autocomplete elements bottom-to-top (UE 4.26 default bOrderTopToBottom = false)
        const int numElems = static_cast<int>(elements.size());
        for (int i = 0; i < numElems; ++i) {
            const auto& elem = elements[static_cast<size_t>(i)];
            const bool bCursorLine = (i == acCursor);
            const bool bMoreLine = (hasMoreMatches && i == numElems - 1);

            ImU32 leftCol = bMoreLine
                ? UE4ConsoleDefs::kAutoCompleteFadedColor
                : (elem.IsHistory
                    ? UE4ConsoleDefs::kHistoryColor
                    : (elem.IsCVar ? UE4ConsoleDefs::kAutoCompleteCVarColor : UE4ConsoleDefs::kAutoCompleteCommandColor));
            ImU32 rightCol = UE4ConsoleDefs::kAutoCompleteFadedColor;

            if (bCursorLine) {
                dl->AddRectFilled(
                    ImVec2(std::floor(leftPos + leadW), std::floor(y)),
                    ImVec2(std::floor(leftPos + leadW + maxWidth), std::floor(y + yl)),
                    UE4ConsoleDefs::kCursorLineColor
                );
                leftCol = UE4ConsoleDefs::kCursorColor;
            }

            if (elem.IsHistory) {
                std::swap(leftCol, rightCol);
            }

            const std::string& leftStr = elem.IsHistory ? elem.Desc : elem.Command;
            const std::string& rightStr = elem.IsHistory ? elem.Command : elem.Desc;

            const float cmdW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, elem.Command.c_str()).x;
            float cmdXOffset = 0.0f;
            if (bMoreLine) {
                cmdXOffset = (std::min)((maxWidth * 0.5f) - (cmdW * 0.5f), maxLeftWidth + UE4ConsoleDefs::kAutocompleteGap);
                if (cmdXOffset < 0.0f) cmdXOffset = 0.0f;
            }

            DrawShadowText(dl, font, fontSize, ImVec2(std::floor(leftPos + cmdXOffset + leadW), std::floor(y)), leftCol, leftStr);

            if (!rightStr.empty()) {
                const float descW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, rightStr.c_str()).x;
                float descX = leftPos + leadW + UE4ConsoleDefs::kAutocompleteGap;
                const float overflow = descX + maxLeftWidth + descW - clipX;
                if (overflow > 0.0f) {
                    descX = (std::max)(descX + cmdW, descX + maxLeftWidth - overflow);
                } else {
                    descX += maxLeftWidth;
                }
                DrawShadowText(dl, font, fontSize, ImVec2(std::floor(descX), std::floor(y)), rightCol, rightStr);
            }

            y -= yl;
        }
    }

    // 6. Underscore cursor "_" (exact UE 4.26: (UserInputLinePos.X + xlCursor, UserInputLinePos.Y - 1.0f - yl))
    const std::string upToCursor = std::string(UE4ConsoleDefs::kLeadingInputText) + typedStr.substr(0, static_cast<size_t>(typedStrPos));
    const float cursorX = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, upToCursor.c_str()).x;
    DrawShadowText(dl, font, fontSize, ImVec2(std::floor(leftPos + cursorX), std::floor(userInputLineY - 1.0f - yl)), UE4ConsoleDefs::kCursorColor, "_");
}

void ConsoleOverlay::RenderUI() {
    const ConsoleMode mode = Mode();
    if (mode == ConsoleMode::Closed) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const float clipX = io.DisplaySize.x;
    const float clipY = io.DisplaySize.y;

    if (mode == ConsoleMode::Mini) {
        // PostRender_Console_Typing: flush to bottom (0, ClipY)
        RenderInputLine(0.0f, clipY, clipX, clipY);
        return;
    }

    // PostRender_Console_Open: top 75% scrollback buffer + input line directly below
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();
    const float yl = (std::max)(font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "M").y, fontSize);

    const float height = std::floor(clipY * 0.75f);
    const float leftPos = 0.0f;

    // Background tile for scrollback: (0, 0) size (ClipX, Height - yl)
    dl->AddRectFilled(ImVec2(leftPos, 0.0f), ImVec2(leftPos + clipX, std::floor(height - yl)), UE4ConsoleDefs::kBackgroundColor);

    std::vector<std::string> scrollCopy;
    int sbPos = 0;
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        scrollCopy = s_Scrollback;
        sbPos = s_SBPos;
    }

    if (!scrollCopy.empty()) {
        int idx = static_cast<int>(scrollCopy.size()) - 1 - sbPos;
        float y = height - yl;
        dl->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(clipX, std::floor(height - yl)), true);
        while (y > -yl && idx >= 0) {
            if (idx < static_cast<int>(scrollCopy.size())) {
                dl->AddText(font, fontSize, ImVec2(leftPos, std::floor(y)), UE4ConsoleDefs::kScrollbackTextColor, scrollCopy[static_cast<size_t>(idx)].c_str());
            }
            --idx;
            y -= yl;
        }
        dl->PopClipRect();
    }

    // Input line at (0, Height + 6)
    RenderInputLine(leftPos, height + 6.0f, clipX, clipY);
}

HRESULT STDMETHODCALLTYPE ConsoleOverlay::HookedPresent(void* pSwapChain, UINT SyncInterval, UINT Flags) {
    auto orig = reinterpret_cast<PresentFn>(s_OriginalPresent);
    if (!orig) {
        return S_OK;
    }

    if (!s_ImGuiReady) {
        InitImGui(pSwapChain);
    }
    if (s_ImGuiReady && !s_RTV) {
        CreateRenderTarget(pSwapChain);
    }

    if (s_ImGuiReady && s_RTV && Mode() != ConsoleMode::Closed) {
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        RenderUI();

        ImGui::Render();
        auto* ctx = static_cast<ID3D11DeviceContext*>(s_Context);
        auto* rtv = static_cast<ID3D11RenderTargetView*>(s_RTV);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }

    return orig(static_cast<IDXGISwapChain*>(pSwapChain), SyncInterval, Flags);
}

HRESULT STDMETHODCALLTYPE ConsoleOverlay::HookedResizeBuffers(void* pSwapChain, UINT BufferCount, UINT Width, UINT Height, int NewFormat, UINT SwapChainFlags) {
    auto orig = reinterpret_cast<ResizeBuffersFn>(s_OriginalResize);
    CleanupRenderTarget();
    return orig(static_cast<IDXGISwapChain*>(pSwapChain), BufferCount, Width, Height, static_cast<DXGI_FORMAT>(NewFormat), SwapChainFlags);
}

}

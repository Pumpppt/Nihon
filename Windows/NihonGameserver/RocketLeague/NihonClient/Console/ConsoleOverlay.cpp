#include "ConsoleOverlay.h"
#include "ConsoleUnlocker.h"
#include "../Core/Logger.h"

#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <cctype>
#include <cstring>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace NihonConsole {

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
    s_InputBuf[0] = '\0';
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
            if (s_Scrollback.size() > 250) {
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

std::vector<GameCommandEntry> ConsoleOverlay::GetSuggestions(const std::string& input) {
    std::vector<GameCommandEntry> out;
    if (input.empty()) {
        return out;
    }
    std::string low = input;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    for (const auto& entry : s_GameCommands) {
        std::string clow = entry.Command;
        std::transform(clow.begin(), clow.end(), clow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (clow.rfind(low, 0) == 0 && clow != low) {
            out.push_back(entry);
            if (out.size() >= 8) {
                break;
            }
        }
    }
    return out;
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
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;
    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.WindowPadding = ImVec2(10.0f, 6.0f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0x18 / 255.0f, 0x18 / 255.0f, 0x18 / 255.0f, 0.94f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.65f, 0.65f, 0.65f, 0.60f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    style.Colors[ImGuiCol_Text] = ImVec4(0.94f, 0.94f, 0.94f, 1.0f);

    ImGui_ImplWin32_Init(s_GameHwnd);
    ImGui_ImplDX11_Init(dev, ctx);

    if (s_GameHwnd && !s_OriginalWndProc) {
        s_OriginalWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(s_GameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ConsoleOverlay::HookedWndProc))
        );
        Logger::Info("ImGui DX11 initialized on HWND=0x%llX",
                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(s_GameHwnd)));
    }

    s_ImGuiReady = true;
    return true;
}

LRESULT CALLBACK ConsoleOverlay::HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const ConsoleMode mode = Mode();

    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        if (wParam == VK_F8) {
            ConsoleMode next = ConsoleMode::Closed;
            if (mode == ConsoleMode::Closed) next = ConsoleMode::Mini;
            else if (mode == ConsoleMode::Mini) next = ConsoleMode::Full;
            SetMode(next);
            if (next != ConsoleMode::Closed) {
                s_RequestFocus.store(true);
            }
            return 0;
        }
        if (mode != ConsoleMode::Closed && wParam == VK_ESCAPE) {
            SetMode(ConsoleMode::Closed);
            return 0;
        }
    }

    if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
        if (wParam == VK_F8) {
            return 0;
        }
    }

    if (mode != ConsoleMode::Closed) {
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);

        if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP ||
            msg == WM_CHAR || msg == WM_MOUSEWHEEL) {
            return 0;
        }
    }

    return CallWindowProcW(s_OriginalWndProc, hWnd, msg, wParam, lParam);
}

static int InputTextCallback(ImGuiInputTextCallbackData* data) {
    auto* userData = static_cast<std::pair<std::vector<std::string>*, int*>*>(data->UserData);
    if (!userData) {
        return 0;
    }
    auto& history = *userData->first;
    int& histIdx = *userData->second;

    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (history.empty()) {
            return 0;
        }
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (histIdx < 0) histIdx = static_cast<int>(history.size()) - 1;
            else if (histIdx > 0) --histIdx;
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            if (histIdx >= 0) {
                if (histIdx + 1 < static_cast<int>(history.size())) ++histIdx;
                else histIdx = -1;
            }
        }
        data->DeleteChars(0, data->BufTextLen);
        if (histIdx >= 0 && histIdx < static_cast<int>(history.size())) {
            data->InsertChars(0, history[static_cast<size_t>(histIdx)].c_str());
        }
    }
    return 0;
}

void ConsoleOverlay::RenderUI() {
    const ConsoleMode mode = Mode();
    if (mode == ConsoleMode::Closed) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const float screenW = io.DisplaySize.x;
    const float screenH = io.DisplaySize.y;
    const float marginX = 16.0f;
    const float marginBottom = 14.0f;
    const float barW = screenW - marginX * 2.0f;
    const float barH = 38.0f;
    const float barY = screenH - barH - marginBottom;

    constexpr ImGuiWindowFlags kBaseFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoSavedSettings;

    std::vector<std::string> scrollCopy;
    std::vector<GameCommandEntry> suggestions;
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        scrollCopy = s_Scrollback;
        suggestions = GetSuggestions(s_InputBuf);
    }

    if (mode == ConsoleMode::Full) {
        const float gap = 8.0f;
        const float panelH = screenH * 0.42f;
        const float panelY = barY - gap - panelH;

        ImGui::SetNextWindowPos(ImVec2(marginX, panelY), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(barW, panelH), ImGuiCond_Always);
        if (ImGui::Begin("##NihonConsoleLog", nullptr, kBaseFlags)) {
            for (const auto& line : scrollCopy) {
                if (!line.empty() && line[0] == '>') {
                    ImGui::TextUnformatted(line.c_str());
                } else {
                    ImGui::TextColored(ImVec4(0.78f, 0.80f, 0.84f, 1.0f), "%s", line.c_str());
                }
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::End();
    }

    if (!suggestions.empty() && mode == ConsoleMode::Mini) {
        const float rowH = ImGui::GetTextLineHeightWithSpacing();
        const float boxH = static_cast<float>(suggestions.size()) * rowH + 14.0f;
        const float boxY = barY - 4.0f - boxH;

        ImGui::SetNextWindowPos(ImVec2(marginX, boxY), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2((std::min)(barW, 760.0f), boxH), ImGuiCond_Always);
        if (ImGui::Begin("##NihonConsoleAutoComplete", nullptr, kBaseFlags | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs)) {
            for (size_t i = 0; i < suggestions.size(); ++i) {
                const auto& sug = suggestions[i];
                if (i == 0) {
                    ImVec2 pMin = ImGui::GetCursorScreenPos();
                    ImVec2 pMax(pMin.x + ImGui::GetContentRegionAvail().x, pMin.y + ImGui::GetTextLineHeight());
                    ImGui::GetWindowDrawList()->AddRectFilled(pMin, pMax, IM_COL32(20, 76, 30, 220), 2.0f);
                }
                if (!sug.Desc.empty()) {
                    ImGui::Text("> %s  -  %s", sug.Command.c_str(), sug.Desc.c_str());
                } else {
                    ImGui::Text("> %s", sug.Command.c_str());
                }
            }
        }
        ImGui::End();
    }

    ImGui::SetNextWindowPos(ImVec2(marginX, barY), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(barW, barH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 7.0f));
    if (ImGui::Begin("##NihonConsoleInputBar", nullptr, kBaseFlags | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(">");
        ImGui::SameLine(0.0f, 8.0f);

        if (s_RequestFocus.exchange(false)) {
            ImGui::SetKeyboardFocusHere();
        }

        if (ImGui::IsKeyPressed(ImGuiKey_Tab) && !suggestions.empty()) {
            strncpy_s(s_InputBuf, sizeof(s_InputBuf), suggestions[0].Command.c_str(), _TRUNCATE);
            s_RequestFocus.store(true);
        }

        std::pair<std::vector<std::string>*, int*> cbData{ &s_History, &s_HistoryIdx };
        ImGui::SetNextItemWidth(-1.0f);
        const bool submitted = ImGui::InputText(
            "##cmd",
            s_InputBuf,
            sizeof(s_InputBuf),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
            InputTextCallback,
            &cbData
        );

        if (submitted) {
            std::string cmd(s_InputBuf);
            s_InputBuf[0] = '\0';
            s_HistoryIdx = -1;
            s_RequestFocus.store(true);

            if (!cmd.empty()) {
                {
                    std::lock_guard<std::mutex> lock(s_Mutex);
                    s_History.push_back(cmd);
                    if (s_History.size() > 64) {
                        s_History.erase(s_History.begin());
                    }
                }
                if (_stricmp(cmd.c_str(), "clear") == 0) {
                    std::lock_guard<std::mutex> lock(s_Mutex);
                    s_Scrollback.clear();
                } else {
                    AddOutputLine(Utf8ToWide("> " + cmd));
                    ConsoleUnlocker::QueueCommand(Utf8ToWide(cmd));
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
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

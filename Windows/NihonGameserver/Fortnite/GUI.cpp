#include "pch.h"
#include "../Public/GUI.h"
#include "../../FortniteGame/Public/BattleRoyaleGamePhaseLogic.h"
#include "../../FortniteGame/Public/BuildingSMActor.h"
#include "../../ImGui/imgui.h"
#include "../../ImGui/imgui_impl_dx11.h"
#include "../../ImGui/imgui_impl_win32.h"
#include "../Public/Configuration.h"
#include "../Public/Events.h"
#include "../Public/InterFonts.h"
#include "../Public/LogoData.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <d3d11.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <objbase.h>
#include <wincodec.h>
#include <windowsx.h>
#include <dwmapi.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "dwmapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

UINT g_ResizeWidth = 0, g_ResizeHeight = 0;

namespace
{
    // ---- palette: #121214 base, pink accent -------------------------------------------
    ImVec4 Hex(unsigned rgb, float a = 1.0f)
    {
        return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, a);
    }
    ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

    const ImVec4 kBg = Hex(0x121214);
    const ImVec4 kCard = Hex(0x1A0D14);      // deep rose-black, sits on the pink mesh
    const ImVec4 kFrame = Hex(0x2D1523);     // plum: inputs, buttons, window buttons
    const ImVec4 kFrameHi = Hex(0x421E31);   // plum, hovered
    const ImVec4 kPress = Hex(0x562A41);     // plum, pressed / scrollbar grab
    const ImVec4 kPressHi = Hex(0x6E3452);   // scrollbar grab hovered
    const ImVec4 kBorder = Hex(0xFFFFFF, 0.10f); // white at 10%: a faint, almost transparent border
    const ImVec4 kAccent = Hex(0xE8186D);
    const ImVec4 kAccentHi = Hex(0xF48FB1);
    const ImVec4 kAccentLo = Hex(0xC20745);
    const ImVec4 kAccentUp = Hex(0xF10562);
    const ImVec4 kTabIdle = Hex(0xFDBDCC, 0.62f);  // idle category text, pale pink
    const ImVec4 kTabHover = Hex(0xFDBDCC, 0.95f);
    const ImVec4 kGlass = Hex(0xFFFFFF, 0.10f);    // cards, pills, buttons, checkboxes, window buttons
    const ImVec4 kGlassHi = Hex(0xFFFFFF, 0.16f);
    const ImVec4 kGlassDown = Hex(0xFFFFFF, 0.22f);
    const ImVec4 kPillOn = Hex(0xE8186D, 0.40f);   // active sub category pill, Play
    const ImVec4 kPillOnHi = Hex(0xE8186D, 0.52f);
    const ImVec4 kPillOnDown = Hex(0xE8186D, 0.64f);
    const ImVec4 kText = Hex(0xFFFFFF);
    const ImVec4 kDim = Hex(0xFFFFFF); // used to be grey, now full white; status colours (kGood / kWarn / accent) stay coloured
    const ImVec4 kGood = Hex(0x3DDC84);
    const ImVec4 kWarn = Hex(0xFFC107);

    // ---- layout (logical pixels, multiplied by g_Scale) ---------------------------------
    constexpr float kW = 960.0f;
    constexpr float kH = 560.0f;
    constexpr float kBarH = 64.0f;
    constexpr float kPad = 20.0f;
    constexpr float kGap = 14.0f;
    constexpr float kTabPt = 15.0f;
    constexpr float kMainTabPt = 21.0f; // MAIN / DUMP in the top bar
    constexpr float kBodyPt = 16.0f;
    constexpr float kSmall = 12.5f;
    constexpr float kWindowAlpha = 0.96f; // 1.0 = opaque
    bool g_dwmBorder = false; // true when Windows 11 draws the (white 10%) window border itself
    float g_Radius = 14.0f; // logical px, set in Init() once we know how the corners are made

    float g_Scale = 1.0f;
    float S(float v) { return v * g_Scale; }

    HWND g_Hwnd = nullptr;
    ImFont* g_reg = nullptr;
    ImFont* g_semi = nullptr;

    ID3D11ShaderResourceView* g_LogoSRV = nullptr;
    int g_LogoW = 0, g_LogoH = 0;

    char g_fnLabel[24] = "FN --";
    char g_ueLabel[24] = "UE --";

    // per-frame state shared with the pages
    bool g_sdkReady = false;
    bool g_inMatch = false;
    int g_hasEvent = 0;
    AFortGameMode* g_GameMode = nullptr;

    // ---- navigation: top-level tabs + MAIN sub categories, with back / forward history ---
    const char* kTabs[] = { "MAIN", "DUMP" };
    constexpr int kTabCount = 2;

    enum Sub
    {
        SubServer,
        SubPlaylist,
        SubConsole,
        SubZones,
        SubEvents,
        SubSettings,
        SubCount
    };
    const char* kSubNames[SubCount] = { "SERVER", "PLAYLIST", "CONSOLE", "ZONES", "EVENTS", "SETTINGS" };

    int g_tab = 0;
    int g_sub = SubServer;
    std::vector<int> g_hist = { 0 }; // tab * 16 + sub
    int g_hpos = 0;

    int Encode() { return g_tab * 16 + g_sub; }
    void Decode(int v)
    {
        g_tab = v / 16;
        g_sub = v % 16;
    }
    void Navigate(int tab, int sub)
    {
        if (tab == g_tab && sub == g_sub)
            return;
        g_hist.resize(static_cast<size_t>(g_hpos) + 1);
        g_tab = tab;
        g_sub = sub;
        g_hist.push_back(Encode());
        ++g_hpos;
    }

    bool SubVisible(int id)
    {
        switch (id)
        {
        case SubConsole: return g_sdkReady;
        case SubZones: return g_inMatch;
        case SubEvents: return g_inMatch && g_hasEvent == 2;
        default: return true;
        }
    }

    std::vector<std::string> g_cmdLog;

    // ---- style ------------------------------------------------------------------------
    void ApplyStyle()
    {
        ImGuiStyle& s = ImGui::GetStyle();
        s.WindowRounding = g_Radius;
        s.ChildRounding = 12.0f;
        s.FrameRounding = 8.0f;
        s.PopupRounding = 12.0f;
        s.GrabRounding = 8.0f;
        s.ScrollbarRounding = 8.0f;
        s.WindowBorderSize = g_dwmBorder ? 0.0f : 1.0f; // with the DWM border active the OS already draws it
        s.ChildBorderSize = 1.0f;
        s.FrameBorderSize = 1.0f;
        s.PopupBorderSize = 1.0f;
        s.WindowPadding = ImVec2(0, 0);
        s.FramePadding = ImVec2(12, 8);
        s.ItemSpacing = ImVec2(10, 9);
        s.ItemInnerSpacing = ImVec2(8, 6);
        s.GrabMinSize = 16.0f;
        s.ScrollbarSize = 8.0f;
        s.WindowMenuButtonPosition = ImGuiDir_None;

        ImVec4* c = s.Colors;
        c[ImGuiCol_Text] = kText;
        c[ImGuiCol_TextDisabled] = Hex(0xFFFFFF, 0.50f); // disabled controls and input hints stay readable but distinct
        c[ImGuiCol_WindowBg] = kBg;
        c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg] = kCard;
        c[ImGuiCol_Border] = kBorder;
        c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_FrameBg] = kGlass;
        c[ImGuiCol_FrameBgHovered] = kGlassHi;
        c[ImGuiCol_FrameBgActive] = kGlassDown;
        c[ImGuiCol_CheckMark] = kAccent;
        c[ImGuiCol_SliderGrab] = kAccent;
        c[ImGuiCol_SliderGrabActive] = kAccentHi;
        c[ImGuiCol_Button] = kGlass;
        c[ImGuiCol_ButtonHovered] = kGlassHi;
        c[ImGuiCol_ButtonActive] = kGlassDown;
        c[ImGuiCol_Header] = kGlass;
        c[ImGuiCol_HeaderHovered] = kGlassHi;
        c[ImGuiCol_HeaderActive] = kGlassDown;
        c[ImGuiCol_Separator] = kBorder;
        c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab] = kPress;
        c[ImGuiCol_ScrollbarGrabHovered] = kPressHi;
        c[ImGuiCol_ScrollbarGrabActive] = kAccent;
        c[ImGuiCol_TextSelectedBg] = Hex(0xE8186D, 0.35f);
        c[ImGuiCol_NavCursor] = Hex(0xE8186D, 0.60f);

        s.ScaleAllSizes(g_Scale);
        s.FontScaleDpi = g_Scale;
    }

    // ---- logo: embedded in the DLL (LogoData.h), decoded from memory --------------------
    ID3D11ShaderResourceView* LoadLogoTexture(ID3D11Device* device, int* outWidth, int* outHeight)
    {
        *outWidth = 0;
        *outHeight = 0;

        IWICImagingFactory* factory = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            return nullptr;

        ID3D11ShaderResourceView* srv = nullptr;
        IWICStream* stream = nullptr;
        IWICBitmapDecoder* decoder = nullptr;

        if (SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromMemory((WICInProcPointer)LogoPng, (DWORD)sizeof(LogoPng))) &&
            SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
        {
            IWICBitmapFrameDecode* frame = nullptr;
            if (SUCCEEDED(decoder->GetFrame(0, &frame)))
            {
                IWICFormatConverter* converter = nullptr;
                if (SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                    SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
                {
                    UINT width = 0, height = 0;
                    converter->GetSize(&width, &height);

                    if (width > 0 && height > 0)
                    {
                        std::vector<unsigned char> pixels((size_t)width * height * 4);
                        if (SUCCEEDED(converter->CopyPixels(nullptr, width * 4, (UINT)pixels.size(), pixels.data())))
                        {
                            // CPU mip chain. Averaging is done in premultiplied space so edges keep their colour.
                            std::vector<std::vector<unsigned char>> levels;
                            std::vector<UINT> lw, lh;
                            levels.push_back(std::move(pixels));
                            lw.push_back(width);
                            lh.push_back(height);
                            while ((lw.back() > 1 || lh.back() > 1) && levels.size() < 8)
                            {
                                const UINT w = lw.back(), h = lh.back();
                                const UINT nw = (std::max)(1u, w / 2), nh = (std::max)(1u, h / 2);
                                const unsigned char* src = levels.back().data();
                                std::vector<unsigned char> next((size_t)nw * nh * 4);
                                for (UINT y = 0; y < nh; ++y)
                                {
                                    for (UINT x = 0; x < nw; ++x)
                                    {
                                        float r = 0, g = 0, b = 0, a = 0, ur = 0, ug = 0, ub = 0;
                                        for (UINT dy = 0; dy < 2; ++dy)
                                        {
                                            for (UINT dx = 0; dx < 2; ++dx)
                                            {
                                                const UINT sx = (std::min)(w - 1, x * 2 + dx), sy = (std::min)(h - 1, y * 2 + dy);
                                                const unsigned char* p = src + ((size_t)sy * w + sx) * 4;
                                                const float pa = p[3] / 255.0f;
                                                r += p[0] * pa; g += p[1] * pa; b += p[2] * pa; a += pa;
                                                ur += p[0]; ug += p[1]; ub += p[2];
                                            }
                                        }
                                        unsigned char* o = &next[((size_t)y * nw + x) * 4];
                                        if (a > 0.0001f)
                                        {
                                            o[0] = (unsigned char)(r / a + 0.5f);
                                            o[1] = (unsigned char)(g / a + 0.5f);
                                            o[2] = (unsigned char)(b / a + 0.5f);
                                        }
                                        else
                                        {
                                            o[0] = (unsigned char)(ur / 4.0f + 0.5f);
                                            o[1] = (unsigned char)(ug / 4.0f + 0.5f);
                                            o[2] = (unsigned char)(ub / 4.0f + 0.5f);
                                        }
                                        o[3] = (unsigned char)((a / 4.0f) * 255.0f + 0.5f);
                                    }
                                }
                                levels.push_back(std::move(next));
                                lw.push_back(nw);
                                lh.push_back(nh);
                            }

                            std::vector<D3D11_SUBRESOURCE_DATA> subs(levels.size());
                            for (size_t i = 0; i < levels.size(); ++i)
                            {
                                subs[i].pSysMem = levels[i].data();
                                subs[i].SysMemPitch = lw[i] * 4;
                            }

                            D3D11_TEXTURE2D_DESC desc{};
                            desc.Width = width;
                            desc.Height = height;
                            desc.MipLevels = (UINT)levels.size();
                            desc.ArraySize = 1;
                            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                            desc.SampleDesc.Count = 1;
                            desc.Usage = D3D11_USAGE_IMMUTABLE;
                            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                            ID3D11Texture2D* texture = nullptr;
                            if (SUCCEEDED(device->CreateTexture2D(&desc, subs.data(), &texture)))
                            {
                                D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
                                srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                                srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                                srvDesc.Texture2D.MipLevels = (UINT)levels.size();
                                device->CreateShaderResourceView(texture, &srvDesc, &srv);
                                texture->Release();

                                if (srv)
                                {
                                    *outWidth = (int)width;
                                    *outHeight = (int)height;
                                }
                            }
                        }
                    }
                }
                if (converter)
                    converter->Release();
                frame->Release();
            }
        }
        if (decoder)
            decoder->Release();
        if (stream)
            stream->Release();
        factory->Release();
        return srv;
    }

    bool IsWindows11OrNewer()
    {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        if (!nt)
            return false;
        auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")));
        OSVERSIONINFOW vi{};
        vi.dwOSVersionInfoSize = sizeof(vi);
        return fn && fn(&vi) == 0 && vi.dwBuildNumber >= 22000;
    }

    // WinAPI rounded corners. Windows 11: DWM rounds the window itself (anti-aliased).
    // Older systems: clip the window to a rounded rect with SetWindowRgn.
    bool ApplyRoundedCorners(HWND hWnd, float dpi, float scale)
    {
        if (IsWindows11OrNewer())
        {
            const int roundPref = 2; // DWMWCP_ROUND
            // DWM borders cannot carry alpha, so white at 10% is pre-blended over the #121214 base: 0x121214 + 10% white = 0x2A2A2B (COLORREF is BGR)
            const unsigned borderWhite10 = 0x002B2A2A;
            if (SUCCEEDED(DwmSetWindowAttribute(hWnd, 33, &roundPref, sizeof(roundPref)))) // DWMWA_WINDOW_CORNER_PREFERENCE
            {
                DwmSetWindowAttribute(hWnd, 34, &borderWhite10, sizeof(borderWhite10)); // DWMWA_BORDER_COLOR
                g_dwmBorder = true;
                g_Radius = 8.0f * dpi / scale; // DWM's corner radius is 8 dips
                return true;
            }
        }

        g_Radius = 14.0f;
        RECT rc;
        if (!GetClientRect(hWnd, &rc))
            return false;

        const int d = (int)(g_Radius * scale * 2.0f);
        HRGN region = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, d, d);
        if (region && !SetWindowRgn(hWnd, region, TRUE))
            DeleteObject(region); // on success the system owns the region
        return false;
    }

    // ---- small drawing helpers ----------------------------------------------------------
    void DrawChevronDown(ImDrawList* dl, ImVec2 c, ImU32 col)
    {
        const ImVec2 pts[3] = { ImVec2(c.x - S(4.5f), c.y - S(2.0f)), ImVec2(c.x, c.y + S(2.5f)), ImVec2(c.x + S(4.5f), c.y - S(2.0f)) };
        dl->AddPolyline(pts, 3, col, ImDrawFlags_None, S(1.8f));
    }

    // ---- widgets ------------------------------------------------------------------------
    bool Button(const char* label, bool primary, float width = 0.0f)
    {
        if (primary)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, kPillOn);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kPillOnHi);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, kPillOnDown);
        }
        const bool clicked = ImGui::Button(label, ImVec2(width, S(34.0f)));
        if (primary)
            ImGui::PopStyleColor(3);
        return clicked;
    }

    // Checkbox in the UI's own style: rounded glass box with the card outline, accent fill and a white tick when on.
    bool Check(const char* label, bool* value)
    {
        ImGui::PushID(label);
        const float box = S(22.0f);
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const float h = (std::max)(box, ts.y);
        const ImVec2 p = ImGui::GetCursorScreenPos();

        const bool pressed = ImGui::InvisibleButton("##chk", ImVec2(box + S(10.0f) + ts.x, h));
        if (pressed)
            *value = !*value;
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 a(p.x, p.y + (h - box) * 0.5f);
        const ImVec2 b(a.x + box, a.y + box);
        const float r = S(7.0f);

        dl->AddRectFilled(a, b, ImGui::GetColorU32(held ? kGlassDown : (hovered ? kGlassHi : kGlass)), r);
        if (*value)
        {
            dl->AddRectFilled(a, b, ImGui::GetColorU32(held ? kAccentLo : (hovered ? kAccentUp : kAccent)), r);
            const ImVec2 tick[3] = { ImVec2(a.x + box * 0.26f, a.y + box * 0.53f), ImVec2(a.x + box * 0.43f, a.y + box * 0.70f), ImVec2(a.x + box * 0.76f, a.y + box * 0.32f) };
            dl->AddPolyline(tick, 3, ImGui::GetColorU32(Hex(0xFFFFFF)), ImDrawFlags_RoundCornersAll, S(2.4f));
        }
        dl->AddRect(a, b, ImGui::GetColorU32(kBorder), r, ImDrawFlags_None, S(1.0f));

        dl->AddText(ImVec2(b.x + S(10.0f), p.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(kText), label);
        ImGui::PopID();
        return pressed;
    }

    void Row(const char* key, const char* value, const ImVec4* color = nullptr)
    {
        ImGui::TextColored(kDim, "%s", key);
        ImGui::SameLine(S(120.0f));
        if (color)
            ImGui::PushStyleColor(ImGuiCol_Text, *color);
        ImGui::TextWrapped("%s", value);
        if (color)
            ImGui::PopStyleColor();
    }

    void Hint(const char* text)
    {
        ImGui::PushFont(g_reg, kSmall);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kDim, "%s", text);
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
    }

    void Label(const char* text)
    {
        ImGui::TextColored(kDim, "%s", text);
    }

    // fit == true: the card is exactly as tall as its content (title + rows + padding); size.y is ignored.
    // fit == false: the card fills size, used for the cards that hold a scrolling list.
    void BeginCard(const char* id, const char* title, ImVec2 size, bool fit = false)
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kGlass); // same background as the sub category pills and the window buttons
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(18), S(16)));
        if (fit)
            size.y = 0.0f;
        ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders | (fit ? ImGuiChildFlags_AutoResizeY : 0), ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::PushFont(g_semi, 12.5f);
        ImGui::TextColored(kDim, "%s", title);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, S(2)));
    }
    void EndCard() { ImGui::EndChild(); }

    // Row of pill buttons (MAIN sub categories). Returns the clicked sub id or -1.
    int SubPills()
    {
        int clicked = -1;
        ImGui::PushFont(g_semi, 13.0f);
        bool first = true;
        for (int i = 0; i < SubCount; ++i)
        {
            if (!SubVisible(i))
                continue;
            if (!first)
                ImGui::SameLine(0, S(8));
            first = false;

            const bool active = (i == g_sub);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? kPillOn : kGlass);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kPillOnHi : kGlassHi);
            ImGui::PushStyleColor(ImGuiCol_Text, active ? Hex(0xFFFFFF) : kTabIdle);
            if (ImGui::Button(kSubNames[i], ImVec2(S(112.0f), S(30.0f))) && !active)
                clicked = i;
            ImGui::PopStyleColor(3);

            if (active)
            {
                const ImVec2 a = ImGui::GetItemRectMin();
                const ImVec2 b = ImGui::GetItemRectMax();
                {
                    // short bar, touching the button from outside (below it)
                    const float cx = std::round((a.x + b.x) * 0.5f);
                    const float hw = std::round(S(16.0f));
                    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(cx - hw, std::round(b.y)), ImVec2(cx + hw, std::round(b.y) + std::round(S(2.0f))), U32(kAccent), S(1.0f));
                }
            }
        }
        ImGui::PopFont();
        return clicked;
    }

    std::string Narrow(const wchar_t* w)
    {
        std::string out;
        if (!w)
            return out;
        for (; *w; ++w)
            out.push_back(*w < 128 ? (char)*w : '?');
        return out;
    }

    // ---- dumps ----------------------------------------------------------------------------
    // FName::ToString on a bad FName reads unmapped memory (crash at GUI.cpp:558 on 42.40, read of 0x3a2e). The helper that owns
    // the std::string must be separate from the one that owns __try, MSVC rejects both in one function.
    void CopyFNameToBuffer(const FName* Name, char* Out, size_t Capacity)
    {
        auto Text = Name->ToString();
        strncpy_s(Out, Capacity, Text.c_str(), _TRUNCATE);
    }

    bool TryReadFName(const FName* Name, char* Out, size_t Capacity)
    {
        Out[0] = '\0';
        __try
        {
            CopyFNameToBuffer(Name, Out, Capacity);
            return Out[0] != '\0';
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            Out[0] = '\0';
            return false;
        }
    }

    void DumpItems()
    {
        std::stringstream ss;

        ss << "Generated by Erbium (https://github.com/plooshi/Erbium)\n";
        char version[6];

        sprintf_s(version, VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f", VersionInfo.FortniteVersion);
        ss << "Fortnite version: " << version << "\n\n";

        auto RarityEnum = EFortRarity::StaticEnum();
        for (int i = 0; i < TUObjectArray::Num(); i++)
        {
            auto Object = TUObjectArray::GetObjectByIndex(i);
            if (!Object || !Object->Class || Object->IsDefaultObject() || !Object->IsA<UFortWorldItemDefinition>())
                continue;
            auto Item = (UFortWorldItemDefinition*)Object;

            FString Name = UKismetTextLibrary::Conv_TextToString(Item->HasDisplayName() ? Item->DisplayName : Item->ItemName);

            ss << "- " << UKismetSystemLibrary::GetPathName(Item).ToString() << "\n";
            ss << "-     Name: " << (Name.GetData() ? Name.ToString() : "None") << "\n";

            // 42.xx reshuffled UEnum, the name table is no longer at +0x40, so the enum is only trusted on older builds.
            bool bNamedRarity = false;

            if (RarityEnum && VersionInfo.FortniteVersion < 42)
            {
                auto Names = *(TArray<TPair<FName, int64>>*)(__int64(RarityEnum) + 0x40);
                const int NameCount = Names.Num();

                if (NameCount > 0 && NameCount < 64)
                    for (int j = 0; j < NameCount; j++)
                    {
                        auto& Pair = Names[j];
                        auto& Value = Pair.Value();

                        if (Value != Item->Rarity)
                            continue;

                        char NameBuffer[256];
                        if (!TryReadFName(&Pair.Key(), NameBuffer, sizeof(NameBuffer)))
                            continue;

                        std::string str = NameBuffer;
                        auto colcolIdx = str.rfind("::");
                        ss << "-     Rarity: " << (colcolIdx == std::string::npos ? str : str.substr(colcolIdx + 2)) << "\n";
                        bNamedRarity = true;
                    }
            }

            if (!bNamedRarity)
                ss << "-     Rarity: " << (int)Item->Rarity << "\n";
        }

        std::ofstream of("DumpedItems.txt", std::ios::trunc);

        of << ss.str();
        of.close();
    }

    void DumpPlaylists()
    {
        std::stringstream ss;

        ss << "Generated by Erbium (https://github.com/plooshi/Erbium)\n";
        char version[6];

        sprintf_s(version, VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f", VersionInfo.FortniteVersion);
        ss << "Fortnite version: " << version << "\n\n";

        for (int i = 0; i < TUObjectArray::Num(); i++)
        {
            auto Object = TUObjectArray::GetObjectByIndex(i);
            if (!Object || !Object->Class || Object->IsDefaultObject() || !Object->IsA<UFortPlaylistAthena>())
                continue;
            auto Playlist = (UFortPlaylistAthena*)Object;

            FString Name = UKismetTextLibrary::Conv_TextToString(Playlist->UIDisplayName);

            ss << "- " << UKismetSystemLibrary::GetPathName(Playlist).ToString() << "\n";
            ss << "-     Name: " << (Name.GetData() ? Name.ToString() : "None") << "\n";
            if (Playlist->HasMaxPlayers())
                ss << "-     Max players: " << std::to_string(Playlist->MaxPlayers) << "\n";
            if (Playlist->HasMaxSquadSize())
                ss << "-     Squad size: " << std::to_string(Playlist->MaxSquadSize) << "\n";
        }

        std::ofstream of("DumpedPlaylists.txt", std::ios::trunc);

        of << ss.str();
        of.close();
    }

    // ---- background: smooth mesh gradient, rendered once into a texture -----------------------------------
    // Rendering to a texture (instead of drawing a grid of coloured quads every frame) removes every seam and
    // diagonal line, and lets us dither the result so dark gradients never show contour banding.
    struct MeshBlob
    {
        float u, v;     // centre, 0..1 across the window
        float sigma;    // falloff
        float strength; // 0..1
        unsigned rgb;
    };

    // Same palette as the UI (pinks / crimson), no black: the blobs cover the whole window and melt into each other.
    const MeshBlob kMesh[] = {
        { 0.90f, 0.55f, 0.22f, 0.85f, 0xFDBDCC }, // light pink glow, right
        { 0.80f, 0.15f, 0.20f, 0.80f, 0xF10562 }, // hot red-pink, upper right
        { 0.08f, 0.40f, 0.20f, 0.75f, 0xE365A2 }, // magenta, left
        { 0.12f, 0.00f, 0.20f, 0.75f, 0xC20745 }, // crimson, top-left
        { 0.48f, 0.05f, 0.20f, 0.70f, 0xE8186D }, // accent, top
        { 0.30f, 0.86f, 0.22f, 0.90f, 0xE8186D }, // accent, bottom
        { 0.04f, 1.02f, 0.18f, 0.85f, 0xF28DAD }, // soft pink, bottom-left corner
        { 0.62f, 1.02f, 0.22f, 0.80f, 0xC20745 }, // crimson, bottom
        { 1.00f, 1.00f, 0.15f, 0.70f, 0xE365A2 }, // magenta, bottom-right corner
    };

    float SRGBToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
    float LinearToSRGB(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }
    float Smooth(float e0, float e1, float x)
    {
        const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    float Gauss(float u, float v, float cu, float cv, float sigma)
    {
        const float du = u - cu, dv = v - cv;
        return std::exp(-(du * du + dv * dv) / (2.0f * sigma * sigma));
    }

    // colour of the mesh at (u, v), both 0..1
    ImVec4 MeshAt(float u, float v)
    {
        const ImVec4 base = Hex(0x121214);
        const float bl[3] = { SRGBToLinear(base.x), SRGBToLinear(base.y), SRGBToLinear(base.z) };

        // gentle domain warp so the regions flow like a real mesh gradient instead of sitting in round spots
        const float wu = u + 0.055f * std::sin(6.2831853f * (v * 1.15f + 0.10f));
        const float wv = v + 0.055f * std::sin(6.2831853f * (u * 0.95f + 0.30f));

        // blended in linear light so pink -> crimson stays clean instead of going muddy
        float r = 0, g = 0, b = 0, wsum = 0;
        for (const MeshBlob& blob : kMesh)
        {
            const float w = blob.strength * Gauss(wu, wv, blob.u, blob.v, blob.sigma);
            const ImVec4 c = Hex(blob.rgb);
            r += SRGBToLinear(c.x) * w;
            g += SRGBToLinear(c.y) * w;
            b += SRGBToLinear(c.z) * w;
            wsum += w;
        }

        // the black / white layers drawn over this texture do the dimming, so the pink stays fairly strong
        const float k = 0.88f;

        ImVec4 out = base;
        if (wsum > 1e-12f)
        {
            out.x = LinearToSRGB(bl[0] + (r / wsum - bl[0]) * k);
            out.y = LinearToSRGB(bl[1] + (g / wsum - bl[1]) * k);
            out.z = LinearToSRGB(bl[2] + (b / wsum - bl[2]) * k);
        }

        // white effect: two soft glows plus a faint diagonal sheen
        const float sw = (0.55f * u + 0.45f * v) - 0.45f;
        float white = 0.12f * Gauss(u, v, 0.80f, 0.52f, 0.13f)
            + 0.07f * Gauss(u, v, 0.20f, 0.92f, 0.12f)
            + 0.05f * std::exp(-(sw * sw) / (2.0f * 0.12f * 0.12f));
        out.x += (1.0f - out.x) * white;
        out.y += (1.0f - out.y) * white;
        out.z += (1.0f - out.z) * white;
        out.w = 1.0f;
        return out;
    }

    uint32_t Hash2(int x, int y)
    {
        uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }

    constexpr float kBgBlackLayer = 0.40f; // opacity of the black layer over the mesh
    constexpr float kBgWhiteLayer = 0.10f; // opacity of the white layer over the black one

    ID3D11Device* g_bgDevice = nullptr; // set once the D3D device exists
    ID3D11ShaderResourceView* g_bgSRV = nullptr;
    float g_bgW = 0.0f, g_bgH = 0.0f;

    // rebuilt only when the window size changes
    void BuildBackground(float W, float H)
    {
        g_bgW = W;
        g_bgH = H;
        if (g_bgSRV)
        {
            g_bgSRV->Release();
            g_bgSRV = nullptr;
        }
        if (!g_bgDevice)
            return;

        const int tw = (std::max)(1, (int)std::ceil(W));
        const int th = (std::max)(1, (int)std::ceil(H));

        // the (smooth) field is evaluated every `cell` pixels and bilinearly interpolated in float
        constexpr int cell = 4;
        const int gw = tw / cell + 2, gh = th / cell + 2;
        std::vector<float> field((size_t)gw * gh * 3);
        for (int gy = 0; gy < gh; ++gy)
            for (int gx = 0; gx < gw; ++gx)
            {
                const ImVec4 c = MeshAt((std::min)(1.0f, (float)(gx * cell) / (float)tw), (std::min)(1.0f, (float)(gy * cell) / (float)th));
                float* f = &field[((size_t)gy * gw + gx) * 3];
                f[0] = c.x;
                f[1] = c.y;
                f[2] = c.z;
            }

        std::vector<uint32_t> pixels((size_t)tw * th);
        for (int y = 0; y < th; ++y)
        {
            const float fy = (float)y / cell;
            const int iy = (int)fy;
            const float ty = fy - (float)iy;
            for (int x = 0; x < tw; ++x)
            {
                const float fx = (float)x / cell;
                const int ix = (int)fx;
                const float tx = fx - (float)ix;

                const float* f00 = &field[((size_t)iy * gw + ix) * 3];
                const float* f10 = f00 + 3;
                const float* f01 = f00 + (size_t)gw * 3;
                const float* f11 = f01 + 3;

                // triangular-distributed dither, +-1 level: kills banding in the dark ramps
                const uint32_t h = Hash2(x, y);
                const float n = ((float)(h & 0xFFFF) / 65536.0f + (float)(h >> 16) / 65536.0f - 1.0f) / 255.0f;

                uint32_t ch[3];
                for (int i = 0; i < 3; ++i)
                {
                    const float top = f00[i] + (f10[i] - f00[i]) * tx;
                    const float bot = f01[i] + (f11[i] - f01[i]) * tx;
                    const float val = std::clamp(top + (bot - top) * ty + n, 0.0f, 1.0f);
                    ch[i] = (uint32_t)(val * 255.0f + 0.5f);
                }
                pixels[(size_t)y * tw + x] = ch[0] | (ch[1] << 8) | (ch[2] << 16) | 0xFF000000u;
            }
        }

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = (UINT)tw;
        desc.Height = (UINT)th;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA sub{};
        sub.pSysMem = pixels.data();
        sub.SysMemPitch = (UINT)tw * 4;

        ID3D11Texture2D* texture = nullptr;
        if (SUCCEEDED(g_bgDevice->CreateTexture2D(&desc, &sub, &texture)))
        {
            g_bgDevice->CreateShaderResourceView(texture, nullptr, &g_bgSRV);
            texture->Release();
        }
    }

    void DrawBackground(ImDrawList* dl, ImVec2 wp, float W, float H)
    {
        if (W != g_bgW || H != g_bgH)
            BuildBackground(W, H);

        const ImVec2 br(wp.x + W, wp.y + H);

        // layer 1: the pink mesh gradient
        if (g_bgSRV)
            dl->AddImage((ImTextureID)(uintptr_t)g_bgSRV, wp, br);
        else
            dl->AddRectFilled(wp, br, U32(kBg));

        // layer 2: 40% black
        dl->AddRectFilled(wp, br, U32(ImVec4(0.0f, 0.0f, 0.0f, kBgBlackLayer)));

        // layer 3: 10% white
        dl->AddRectFilled(wp, br, U32(ImVec4(1.0f, 1.0f, 1.0f, kBgWhiteLayer)));
    }

    // ---- top bar ---------------------------------------------------------------------------
    void TopBar(ImDrawList* dl, ImVec2 wp, float W)
    {
        // logo + dropdown
        const float lh = std::round(S(34.0f));
        float lw = std::round(lh * 4.3125f);
        if (g_LogoSRV && g_LogoW > 0 && g_LogoH > 0)
        {
            lw = std::round(lh * (float)g_LogoW / (float)g_LogoH);
            // the middle of the NIHON wordmark (not the image box) sits on the bar centerline
            const ImVec2 lmin(std::round(wp.x + S(22.0f)), std::round(wp.y + S(kBarH) * 0.5f - lh * LogoTextCenterY));
            dl->AddImage((ImTextureID)(uintptr_t)g_LogoSRV, lmin, ImVec2(lmin.x + lw, lmin.y + lh));
        }
        ImGui::SetCursorPos(ImVec2(S(16), S(12)));
        ImGui::InvisibleButton("##logo", ImVec2(lw + S(46.0f), S(40)));
        const bool logoHover = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked())
            ImGui::OpenPopup("##logomenu");
        DrawChevronDown(dl, ImVec2(wp.x + S(22.0f) + lw + S(16.0f), wp.y + std::round(S(kBarH) * 0.5f)), U32(logoHover ? kText : kDim));

        ImGui::SetNextWindowPos(ImVec2(wp.x + S(16.0f), wp.y + S(58.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), S(8)));
        if (ImGui::BeginPopup("##logomenu"))
        {
            ImGui::TextColored(kDim, "Erbium");
            ImGui::TextColored(kDim, "%s   %s", g_fnLabel, g_ueLabel);
            ImGui::Separator();
            if (ImGui::Selectable("Minimize"))
                ShowWindow(g_Hwnd, SW_MINIMIZE);
            if (ImGui::Selectable("Close"))
                PostQuitMessage(0);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();

        // tabs
        float x = S(22.0f) + lw + S(50.0f) + S(26.0f); // right after the logo dropdown
        for (int i = 0; i < kTabCount; ++i)
        {
            const ImVec2 ts = g_semi->CalcTextSizeA(S(kMainTabPt), FLT_MAX, 0.0f, kTabs[i]);
            ImGui::SetCursorPos(ImVec2(x - S(10.0f), S(6.0f)));
            ImGui::PushID(i);
            ImGui::InvisibleButton("##tab", ImVec2(ts.x + S(20.0f), S(kBarH) - S(6.0f)));
            ImGui::PopID();
            const bool hover = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked())
                Navigate(i, i == 0 ? g_sub : 0);

            const bool active = (i == g_tab);
            const ImVec4 col = active ? Hex(0xFFFFFF) : (hover ? kTabHover : kTabIdle);
            const ImVec2 tp(std::round(wp.x + x), std::round(wp.y + S(kBarH) * 0.5f - ts.y * 0.5f));
            dl->AddText(g_semi, S(kMainTabPt), tp, U32(col), kTabs[i]);
            if (active)
            {
                const float uy = std::round(tp.y + ts.y + S(2.5f));
                dl->AddRectFilled(ImVec2(tp.x, uy), ImVec2(tp.x + std::round(ts.x), uy + std::round(S(2.5f))), U32(kAccent), S(1.5f));
            }
            x += ts.x + S(34.0f);
        }

        // window buttons, far right
        const float btn = S(30.0f);
        const float closeX = W - S(20.0f) - btn;
        const float minX = closeX - S(6.0f) - btn;
        auto winButton = [&](const char* id, float bx, bool isClose) -> bool {
            ImGui::SetCursorPos(ImVec2(bx, S(17)));
            ImGui::InvisibleButton(id, ImVec2(btn, btn));
            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();
            const ImVec2 a(wp.x + bx, wp.y + S(17.0f)), b(a.x + btn, a.y + btn);
            const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            dl->AddRectFilled(a, b, U32(hovered ? (isClose ? kAccent : kGlassHi) : kGlass), S(9.0f));
            if (isClose)
            {
                const float r = S(4.5f);
                dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), U32(kText), S(1.6f));
                dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x - r, c.y + r), U32(kText), S(1.6f));
            }
            else
            {
                dl->AddRectFilled(ImVec2(c.x - S(5.0f), c.y - S(0.8f)), ImVec2(c.x + S(5.0f), c.y + S(0.8f)), U32(kText), S(0.8f));
            }
            return clicked;
            };
        if (winButton("##minbtn", minX, false))
            ShowWindow(g_Hwnd, SW_MINIMIZE);
        if (winButton("##closebtn", closeX, true))
            PostQuitMessage(0);

        // FN / UE, right side, left of the window buttons
        char ver[64];
        sprintf_s(ver, "%s    %s", g_fnLabel, g_ueLabel);
        const ImVec2 vs = g_reg->CalcTextSizeA(S(kSmall + 1.0f), FLT_MAX, 0.0f, ver);
        dl->AddText(g_reg, S(kSmall + 1.0f), ImVec2(wp.x + minX - S(20.0f) - vs.x, std::round(wp.y + (S(kBarH) - vs.y) * 0.5f)), U32(kAccentHi), ver);

        dl->AddLine(ImVec2(wp.x + 1.0f, wp.y + S(kBarH) - 0.5f), ImVec2(wp.x + W - 1.0f, wp.y + S(kBarH) - 0.5f), U32(kBorder), 1.0f);
    }

    // ---- MAIN > SERVER ---------------------------------------------------------------------
    void PageServer()
    {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float controlsW = std::clamp(avail.x * 0.36f, S(300.0f), S(380.0f)); // wide enough for "Play with current playlist"
        const float wl = avail.x - S(kGap) - controlsW;

        BeginCard("##status", "STATUS", ImVec2(wl, 0), true);
        {
            const bool started = GUI::bStartRequested;
            const char* state = !started ? "idle" : (!g_sdkReady ? "initializing" : (!GUI::bPlaylistConfirmed ? "waiting for playlist" : GUI::gsStatus == NotReady ? "setting up" : (GUI::gsStatus == Joinable ? "joinable" : "match started")));
            const ImVec4* stateCol = !started ? &kDim : (!g_sdkReady ? &kWarn : (!GUI::bPlaylistConfirmed ? &kWarn : GUI::gsStatus == NotReady ? &kWarn : (GUI::gsStatus == Joinable ? &kGood : &kAccentHi)));
            Row("State", state, stateCol);

            if (g_sdkReady && GUI::gsStatus >= Joinable && g_GameMode)
            {
                Row("Players", std::to_string(g_GameMode->HasAlivePlayers() ? g_GameMode->AlivePlayers.Num() : 0).c_str());
                Row("Port", std::to_string(FConfiguration::Port).c_str());
                Row("Uptime", (std::to_string((int)floor(UGameplayStatics::GetTimeSeconds(g_GameMode))) + "s").c_str());
            }
            else
            {
                Row("Port", std::to_string(FConfiguration::Port).c_str());
                ImGui::Dummy(ImVec2(0, S(4)));
                if (started && g_sdkReady && !GUI::bPlaylistConfirmed)
                    Hint("The SDK is ready. Pick a playlist in the PLAYLIST tab and press Play there.");
                else
                    Hint(!started ? "Press Play to initialize the SDK, then choose a playlist in the PLAYLIST tab." : "Hooking and finding offsets. This can take a moment.");
            }
        }
        EndCard();
        ImGui::SameLine(0, S(kGap));

        BeginCard("##controls", "CONTROLS", ImVec2(0, 0), true);
        {
            const float full = ImGui::GetContentRegionAvail().x;
            if (!GUI::bStartRequested)
            {
                if (Button("Play", true, full))
                    GUI::bStartRequested = true;
            }
            else
            {
                ImGui::BeginDisabled(true);
                Button(!g_sdkReady ? "Starting" : (!GUI::bPlaylistConfirmed ? "Waiting for playlist" : "Running"), false, full);
                ImGui::EndDisabled();

                // one-click way out: keep whatever playlist is currently configured
                if (g_sdkReady && !GUI::bPlaylistConfirmed && Button("Play with current playlist", true, full))
                    GUI::bPlaylistConfirmed = true;
            }

            ImGui::Dummy(ImVec2(0, S(2)));
            if (GUI::gsStatus <= Joinable)
                Check("Lategame", &FConfiguration::bLateGame);

            if (g_sdkReady && GUI::gsStatus == Joinable)
            {
                if (Button("Start Bus Early", true, full))
                {
                    if (UFortGameStateComponent_BattleRoyaleGamePhaseLogic::GetDefaultObj())
                    {
                        UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bStartAircraft = true;
                    }
                    else
                        UKismetSystemLibrary::ExecuteConsoleCommand(UWorld::GetWorld(), FString(L"startaircraft"), nullptr);
                }
            }
            else if (GUI::gsStatus > Joinable)
            {
                Hint("Match is live. Zones, events and settings are in the pills above.");
            }
        }
        EndCard();
    }

    // ---- MAIN > PLAYLIST -------------------------------------------------------------------
    // Once the SDK is up we scan every UFortPlaylistAthena the game has loaded and list them. The user picks one,
    // tweaks the options and presses Play: that writes FConfiguration::Playlist and releases Main(), which has
    // been waiting for it, so the playlist is final before the server reads it.
    struct PlaylistEntry
    {
        std::string name;
        std::string path;
        int maxPlayers = -1;
        int squad = -1;
    };

    std::vector<PlaylistEntry> g_playlists;
    bool g_playlistsScanned = false;
    int g_selPlaylist = -1;        // index into g_playlists
    std::wstring g_chosenPlaylist; // FConfiguration::Playlist points into this, so it has to outlive the UI
    char g_plFilter[96] = {};

    std::string Lower(std::string s)
    {
        for (char& ch : s)
            ch = (char)std::tolower((unsigned char)ch);
        return s;
    }

    void ScanPlaylists()
    {
        g_playlists.clear();
        g_selPlaylist = -1;

        for (int i = 0; i < TUObjectArray::Num(); i++)
        {
            auto Object = TUObjectArray::GetObjectByIndex(i);
            if (!Object || !Object->Class || Object->IsDefaultObject() || !Object->IsA<UFortPlaylistAthena>())
                continue;
            auto Playlist = (UFortPlaylistAthena*)Object;

            PlaylistEntry e;
            e.path = UKismetSystemLibrary::GetPathName(Playlist).ToString().c_str();
            if (Playlist->HasUIDisplayName())
            {
                FString Name = UKismetTextLibrary::Conv_TextToString(Playlist->UIDisplayName);
                if (Name.GetData())
                    e.name = std::string(Name.ToString().c_str());
                else if (VersionInfo.FortniteVersion >= 42)
                    e.name = Playlist->UIDisplayName.ToString().c_str();
            }
            if (e.name.empty() || e.name == "None")
            {
                const size_t dot = e.path.find_last_of('.');
                e.name = dot == std::string::npos ? e.path : e.path.substr(dot + 1);
            }
            if (Playlist->HasMaxPlayers())
                e.maxPlayers = (int)Playlist->MaxPlayers;
            if (Playlist->HasMaxSquadSize())
                e.squad = (int)Playlist->MaxSquadSize;
            g_playlists.push_back(std::move(e));
        }

        if (VersionInfo.FortniteVersion >= 42)
        {
            constexpr const wchar_t* kBRSoloPathW = L"/BRPlaylists/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo";
            constexpr const char* kBRSoloPathA = "/BRPlaylists/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo";
            bool bHasBRSolo = false;
            for (const auto& entry : g_playlists)
            {
                if (entry.path == kBRSoloPathA)
                {
                    bHasBRSolo = true;
                    break;
                }
            }
            if (!bHasBRSolo)
            {
                if (auto* LoadedSolo = FindObject<UFortPlaylistAthena>(kBRSoloPathW))
                {
                    PlaylistEntry e;
                    e.path = kBRSoloPathA;
                    e.name = "Playlist_DefaultSolo";
                    if (LoadedSolo->HasMaxPlayers())
                        e.maxPlayers = (int)LoadedSolo->MaxPlayers;
                    if (LoadedSolo->HasMaxSquadSize())
                        e.squad = (int)LoadedSolo->MaxSquadSize;
                    g_playlists.push_back(std::move(e));
                }
                else
                {
                    PlaylistEntry e;
                    e.path = kBRSoloPathA;
                    e.name = "Playlist_DefaultSolo (BRPlaylists)";
                    e.maxPlayers = 100;
                    e.squad = 1;
                    g_playlists.push_back(std::move(e));
                }
            }
        }

        std::sort(g_playlists.begin(), g_playlists.end(), [](const PlaylistEntry& a, const PlaylistEntry& b) {
            const std::string la = Lower(a.name), lb = Lower(b.name);
            return la != lb ? la < lb : a.path < b.path;
            });
        g_playlistsScanned = true;

        // start on the playlist that is configured right now
        std::string current = Narrow(FConfiguration::Playlist);
        if (VersionInfo.FortniteVersion >= 42 && current == "/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo")
            current = "/BRPlaylists/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo";
        for (size_t i = 0; i < g_playlists.size(); ++i)
            if (g_playlists[i].path == current)
            {
                g_selPlaylist = (int)i;
                break;
            }
    }

    void PagePlaylist()
    {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float wl = (avail.x - S(kGap)) * 0.58f;
        const bool picking = !GUI::bPlaylistConfirmed;

        if (picking)
        {
            BeginCard("##picker", "SELECT PLAYLIST", ImVec2(wl, avail.y));
            {
                if (!g_sdkReady)
                {
                    Hint(GUI::bStartRequested ? "Initializing the SDK. The playlists show up in a moment."
                        : "Load every playlist the game has. This initializes the SDK; the server then waits for you to press Play here.");
                    ImGui::Dummy(ImVec2(0, S(6)));
                    if (!GUI::bStartRequested)
                    {
                        if (Button("Load playlists", true, ImGui::GetContentRegionAvail().x))
                            GUI::bStartRequested = true;
                    }
                }
                else
                {
                    if (!g_playlistsScanned)
                        ScanPlaylists();

                    const float refreshW = S(88.0f);
                    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - refreshW - ImGui::GetStyle().ItemSpacing.x);
                    ImGui::InputTextWithHint("##plsearch", "Search playlists", g_plFilter, sizeof(g_plFilter));
                    ImGui::SameLine();
                    if (Button("Refresh", false, refreshW))
                        ScanPlaylists();

                    const std::string count = std::to_string(g_playlists.size()) + " playlists found";
                    ImGui::Dummy(ImVec2(0, S(2)));
                    Hint(count.c_str());
                    ImGui::Dummy(ImVec2(0, S(2)));

                    ImGui::BeginChild("##plist", ImVec2(0, ImGui::GetContentRegionAvail().y), 0, 0);
                    {
                        ImDrawList* ldl = ImGui::GetWindowDrawList();
                        const std::string filter = Lower(g_plFilter);
                        for (int i = 0; i < (int)g_playlists.size(); ++i)
                        {
                            const PlaylistEntry& e = g_playlists[i];
                            if (!filter.empty() && Lower(e.name).find(filter) == std::string::npos && Lower(e.path).find(filter) == std::string::npos)
                                continue;

                            ImGui::PushID(i);
                            const bool sel = (i == g_selPlaylist);
                            if (sel)
                            {
                                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.26f));
                                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.34f));
                                ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.40f));
                            }
                            if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_None, ImVec2(0, S(44.0f))))
                                g_selPlaylist = i;
                            if (sel)
                                ImGui::PopStyleColor(3);

                            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                            ldl->PushClipRect(a, b, true);
                            ldl->AddText(g_semi, S(kBodyPt - 1.0f), ImVec2(a.x + S(10.0f), a.y + S(5.0f)), U32(kText), e.name.c_str());
                            ldl->AddText(g_reg, S(kSmall), ImVec2(a.x + S(10.0f), a.y + S(24.0f)), U32(kDim), e.path.c_str());
                            ldl->PopClipRect();
                            ImGui::PopID();
                        }
                    }
                    ImGui::EndChild();
                }
            }
            EndCard();
        }
        else
        {
            BeginCard("##live", "ACTIVE PLAYLIST", ImVec2(wl, 0), true);
            {
                UFortPlaylistAthena* Playlist = nullptr;
                if (g_sdkReady && g_GameMode && g_GameMode->GameState && GUI::gsStatus >= Joinable && VersionInfo.FortniteVersion >= 3.5 && g_GameMode->HasWarmupRequiredPlayerCount())
                    Playlist = (UFortPlaylistAthena*)(g_GameMode->GameState->HasCurrentPlaylistInfo() ? g_GameMode->GameState->CurrentPlaylistInfo.BasePlaylist : g_GameMode->GameState->CurrentPlaylistData);

                if (Playlist)
                {
                    std::string nameStr("None");
                    if (Playlist->HasUIDisplayName())
                    {
                        FString Name = UKismetTextLibrary::Conv_TextToString(Playlist->UIDisplayName);
                        if (Name.GetData())
                            nameStr = std::string(Name.ToString().c_str());
                    }
                    Row("Name", nameStr.c_str());
                    const std::string pathStr = UKismetSystemLibrary::GetPathName(Playlist).ToString().c_str();
                    Row("Path", pathStr.c_str());
                    if (Playlist->HasMaxPlayers())
                        Row("Max players", std::to_string(Playlist->MaxPlayers).c_str());
                    if (Playlist->HasMaxSquadSize())
                        Row("Squad size", std::to_string(Playlist->MaxSquadSize).c_str());
                }
                else
                {
                    Row("Name", "-", &kDim);
                    Hint("The live playlist shows up once the server is joinable.");
                }
            }
            EndCard();
        }
        ImGui::SameLine(0, S(kGap));

        BeginCard("##configured", "CONFIGURATION", ImVec2(0, 0), true);
        {
            if (picking)
            {
                const bool has = g_selPlaylist >= 0 && g_selPlaylist < (int)g_playlists.size();
                if (has)
                {
                    const PlaylistEntry& e = g_playlists[g_selPlaylist];
                    Row("Playlist", e.name.c_str());
                    Row("Path", e.path.c_str());
                    Row("Max players", e.maxPlayers >= 0 ? std::to_string(e.maxPlayers).c_str() : "-");
                    Row("Squad size", e.squad >= 0 ? std::to_string(e.squad).c_str() : "-");
                }
                else
                {
                    Row("Playlist", "-", &kDim);
                    Hint(g_sdkReady ? "Pick a playlist from the list." : "Load the playlists first, then pick one.");
                }

                ImGui::Dummy(ImVec2(0, S(8)));
                Check("Lategame", &FConfiguration::bLateGame);
                ImGui::Dummy(ImVec2(0, S(8)));

                ImGui::BeginDisabled(!g_sdkReady || !has);
                if (Button("Play", true, ImGui::GetContentRegionAvail().x))
                {
                    g_chosenPlaylist = std::wstring(g_playlists[g_selPlaylist].path.begin(), g_playlists[g_selPlaylist].path.end());
                    FConfiguration::Playlist = g_chosenPlaylist.c_str();
                    GUI::bPlaylistConfirmed = true;
                }
                ImGui::EndDisabled();
                ImGui::Dummy(ImVec2(0, S(4)));
                Hint("Play starts the server with the selected playlist and the options above.");
            }
            else
            {
                Row("Playlist", Narrow(FConfiguration::Playlist).c_str());
                ImGui::Dummy(ImVec2(0, S(4)));
                if (GUI::gsStatus <= Joinable)
                    Check("Lategame", &FConfiguration::bLateGame);
                Hint("The playlist is locked in for this session. Restart to pick another one.");
            }
        }
        EndCard();
    }

    // ---- MAIN > CONSOLE --------------------------------------------------------------------
    void PageConsole()
    {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        BeginCard("##console", "CONSOLE", avail);

        static char input[1024] = {};
        const float runW = S(84.0f);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - runW - ImGui::GetStyle().ItemSpacing.x);
        const bool enter = ImGui::InputTextWithHint("##cmd", "Type a console command and press Enter", input, sizeof(input), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((Button("Run", true, runW) || enter) && input[0])
        {
            std::string str = input;
            auto wstr = std::wstring(str.begin(), str.end());
            UKismetSystemLibrary::ExecuteConsoleCommand(UWorld::GetWorld(), FString(wstr.c_str()), nullptr);
            g_cmdLog.push_back(str);
            if (g_cmdLog.size() > 200)
                g_cmdLog.erase(g_cmdLog.begin());
            input[0] = '\0';
            ImGui::SetKeyboardFocusHere(-1);
        }

        ImGui::PushStyleColor(ImGuiCol_ChildBg, kGlass);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(10)));
        ImGui::BeginChild("##log", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::PushFont(g_reg, 14.0f);
        if (g_cmdLog.empty())
            ImGui::TextColored(kDim, "Executed commands show up here.");
        for (const std::string& line : g_cmdLog)
            ImGui::Text("> %s", line.c_str());
        ImGui::PopFont();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
            ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
        EndCard();
    }

    // ---- MAIN > ZONES ----------------------------------------------------------------------
    void PageZones()
    {
        if (!g_GameMode)
            return;

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float wl = (avail.x - S(kGap)) * 0.5f;

        BeginCard("##zonectl", "SAFE ZONE", ImVec2(wl, 0), true);
        {
            const float full = ImGui::GetContentRegionAvail().x;
            if (Button("Pause Safe Zone", false, full))
            {
                UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bPausedZone = true;
                if (g_GameMode->HasbSafeZonePaused())
                    g_GameMode->bSafeZonePaused = true;
                UKismetSystemLibrary::ExecuteConsoleCommand(UWorld::GetWorld(), FString(L"pausesafezone"), nullptr);
            }

            if (Button("Resume Safe Zone", false, full))
            {
                UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bPausedZone = false;
                if (g_GameMode->HasbSafeZonePaused())
                    g_GameMode->bSafeZonePaused = false;
                UKismetSystemLibrary::ExecuteConsoleCommand(UWorld::GetWorld(), FString(L"startsafezone"), nullptr);
            }
        }
        EndCard();
        ImGui::SameLine(0, S(kGap));

        BeginCard("##zoneshrink", "SHRINK", ImVec2(0, 0), true);
        {
            const float full = ImGui::GetContentRegionAvail().x;
            if (Button("Start Shrinking Safe Zone", true, full))
            {
                if (g_GameMode->HasSafeZoneIndicator())
                {
                    if (g_GameMode->SafeZoneIndicator)
                        g_GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
                }
                else
                {
                    auto GamePhaseLogic = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::Get(UWorld::GetWorld());

                    if (GamePhaseLogic->SafeZoneIndicator)
                        GamePhaseLogic->SafeZoneIndicator->SafeZoneStartShrinkTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
                }
            }

            if (Button("Skip Safe Zone", false, full))
            {
                if (g_GameMode->HasSafeZoneIndicator())
                {
                    if (g_GameMode->SafeZoneIndicator)
                    {
                        g_GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
                        g_GameMode->SafeZoneIndicator->SafeZoneFinishShrinkTime = g_GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime + 0.05f;
                    }
                }
                else
                {
                    auto GamePhaseLogic = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::Get(UWorld::GetWorld());

                    if (GamePhaseLogic->SafeZoneIndicator)
                    {
                        GamePhaseLogic->SafeZoneIndicator->SafeZoneStartShrinkTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
                        GamePhaseLogic->SafeZoneIndicator->SafeZoneFinishShrinkTime = GamePhaseLogic->SafeZoneIndicator->SafeZoneStartShrinkTime + 0.05f;
                    }
                }
            }
        }
        EndCard();
    }

    // ---- MAIN > EVENTS ---------------------------------------------------------------------
    void PageEvents()
    {
        BeginCard("##event", "EVENT", ImVec2(S(300.0f), 0), true);
        if (Button("Start Event", true, ImGui::GetContentRegionAvail().x))
            Events::StartEvent();
        EndCard();
    }

    // ---- MAIN > SETTINGS -------------------------------------------------------------------
    void PageSettings()
    {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float usable = avail.x - S(kGap) * 2.0f;
        const float w = usable * 0.30f; // checkboxes / buttons
        const float wBalance = usable * 0.40f; // sliders want the room

        BeginCard("##gameplay", "GAMEPLAY", ImVec2(w, 0), true);
        Check("Infinite Materials", &FConfiguration::bInfiniteMats);
        Check("Infinite Ammo", &FConfiguration::bInfiniteAmmo);
        Check("Keep Inventory", &FConfiguration::bKeepInventory);
        EndCard();
        ImGui::SameLine(0, S(kGap));

        BeginCard("##balance", "BALANCE", ImVec2(wBalance, 0), true);
        Label("Siphon amount");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##siphon", &FConfiguration::SiphonAmount, 0, 200);
        ImGui::Dummy(ImVec2(0, S(4)));
        Label("Tick rate");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##tickrate", &FConfiguration::MaxTickRate, 30, 120);
        EndCard();
        ImGui::SameLine(0, S(kGap));

        BeginCard("##maintenance", "MAINTENANCE", ImVec2(0, 0), true);
        {
            const float full = ImGui::GetContentRegionAvail().x;
            ImGui::BeginDisabled(!g_sdkReady);
            if (Button("Reset Builds", false, full) && g_sdkReady)
            {
                TArray<ABuildingSMActor*> Builds;
                Utils::GetAll<ABuildingSMActor>(Builds);

                for (auto& Build : Builds)
                    if (Build->bPlayerPlaced)
                        Build->K2_DestroyActor();

                Builds.Free();
            }

            if (Button("Destroy Floor Loot", false, full) && g_sdkReady)
            {
                TArray<AFortPickupAthena*> Pickups;
                Utils::GetAll<AFortPickupAthena>(Pickups);

                for (auto& Pickup : Pickups)
                    Pickup->K2_DestroyActor();

                Pickups.Free();
            }
            ImGui::EndDisabled();
            if (!g_sdkReady)
                Hint("Available once the SDK is initialized.");
        }
        EndCard();
    }

    // ---- DUMP: one flat page, no sub categories ----------------------------------------------
    void PageDump()
    {
        BeginCard("##dumper", "DUMPER", ImVec2(S(300.0f), 0), true);
        {
            static auto PlaylistClass = g_sdkReady ? UFortPlaylistAthena::StaticClass() : nullptr;
            if (g_sdkReady && !PlaylistClass)
                PlaylistClass = UFortPlaylistAthena::StaticClass();

            ImGui::BeginDisabled(!g_sdkReady);
            if (Button("Dump Items", true, ImGui::GetContentRegionAvail().x) && g_sdkReady)
                DumpItems();

            ImGui::BeginDisabled(!PlaylistClass);
            if (Button("Dump Playlists", false, ImGui::GetContentRegionAvail().x) && PlaylistClass)
                DumpPlaylists();
            ImGui::EndDisabled();
            ImGui::EndDisabled();

            ImGui::Dummy(ImVec2(0, S(4)));
            Hint(g_sdkReady ? "Writes DumpedItems.txt and DumpedPlaylists.txt next to the game." : "Available once the SDK is initialized.");
        }
        EndCard();
    }
} // namespace

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
            return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam);
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProc(hWnd, msg, wParam, lParam);
}

void GUI::Init()
{
    ImGui_ImplWin32_EnableDpiAwareness();
    const float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    // keep the window inside the work area on small screens / high DPI
    RECT work{ 0, 0, 1920, 1080 };
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
    const float workW = (float)(work.right - work.left);
    const float workH = (float)(work.bottom - work.top);
    const float fit = (std::min)(1.0f, (std::min)(0.92f * workW / (kW * dpi), 0.92f * workH / (kH * dpi)));
    g_Scale = dpi * fit;

    const int winW = (int)(kW * g_Scale);
    const int winH = (int)(kH * g_Scale);

    WNDCLASS wc{};
    wc.lpszClassName = L"ErbiumWC";
    wc.lpfnWndProc = WndProc;
    RegisterClass(&wc);

    auto hWnd = CreateWindow(wc.lpszClassName, L"Erbium", WS_POPUP, work.left + ((int)workW - winW) / 2, work.top + ((int)workH - winH) / 2, winW, winH, nullptr, nullptr, nullptr, nullptr);
    g_Hwnd = hWnd;
    ApplyRoundedCorners(hWnd, dpi, g_Scale);

    // window opacity (kWindowAlpha, 1.0 = fully opaque)
    SetWindowLongPtr(hWnd, GWL_EXSTYLE, GetWindowLongPtr(hWnd, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(hWnd, 0, (BYTE)(kWindowAlpha * 255.0f), LWA_ALPHA);

    IDXGISwapChain* g_pSwapChain = nullptr;
    ID3D11Device* g_pd3dDevice = nullptr;
    ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;

    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_0,
    };
    HRESULT res =
        D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res =
        D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK)
    {
        // no panel available, don't leave Main() waiting for a Play click that can't happen
        bStartRequested = true;
        bPlaylistConfirmed = true;
        return;
    }

    ID3D11RenderTargetView* g_mainRenderTargetView;

    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();

    ShowWindow(hWnd, SW_SHOWDEFAULT);
    UpdateWindow(hWnd);
    DWORD dwMyID = ::GetCurrentThreadId();
    DWORD dwCurID = ::GetWindowThreadProcessId(hWnd, NULL);
    AttachThreadInput(dwCurID, dwMyID, TRUE);
    SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE);
    SetWindowPos(hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE);
    SetForegroundWindow(hWnd);
    SetFocus(hWnd);
    SetActiveWindow(hWnd);
    AttachThreadInput(dwCurID, dwMyID, FALSE);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;

    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    g_reg = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(UiFonts::kInterRegular), static_cast<int>(UiFonts::kInterRegularSize), kBodyPt, &cfg);
    g_semi = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(UiFonts::kInterSemiBold), static_cast<int>(UiFonts::kInterSemiBoldSize), kTabPt, &cfg);
    if (g_reg)
        io.FontDefault = g_reg;
    if (!g_semi)
        g_semi = g_reg;
    ApplyStyle();

    ImGui_ImplWin32_Init(hWnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_LogoSRV = LoadLogoTexture(g_pd3dDevice, &g_LogoW, &g_LogoH);
    g_bgDevice = g_pd3dDevice;

    // #121214
    const float clear_color[4] = { 18.0f / 255.0f, 18.0f / 255.0f, 20.0f / 255.0f, 1.0f };
    bool done = false;
    bool g_SwapChainOccluded = false;
    bool versionsCached = false;

    while (!done)
    {
        MSG msg;

        while (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }

        if (done)
            break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
        {
            Sleep(10);
            continue;
        }

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0)
        {
            g_mainRenderTargetView->Release();

            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;

            ID3D11Texture2D* pBackBuffer2;
            g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer2));
            g_pd3dDevice->CreateRenderTargetView(pBackBuffer2, nullptr, &g_mainRenderTargetView);
            pBackBuffer2->Release();
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        g_sdkReady = bSdkReady;

        // everything below that touches VersionInfo / UWorld only runs once the SDK is up
        if (g_sdkReady && !versionsCached)
        {
            versionsCached = true;
            char fnVer[16];
            char ueVer[16];
            if (VersionInfo.EngineVersion >= 5.0)
            {
                sprintf_s(fnVer, "%.2f", VersionInfo.FortniteVersion);
                sprintf_s(ueVer, "%.1f", VersionInfo.EngineVersion);
            }
            else if (VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2)
            {
                sprintf_s(fnVer, "%.2f", VersionInfo.FortniteVersion);
                sprintf_s(ueVer, "%.2f", VersionInfo.EngineVersion);
            }
            else
            {
                sprintf_s(fnVer, "%.1f", VersionInfo.FortniteVersion);
                sprintf_s(ueVer, "%.2f", VersionInfo.EngineVersion);
            }
            sprintf_s(g_fnLabel, "FN %s", fnVer);
            sprintf_s(g_ueLabel, "UE %s", ueVer);

            wchar_t title[67];
            swprintf_s(title, L"Erbium (%S, %S)", g_fnLabel, g_ueLabel);
            SetWindowTextW(g_Hwnd, title);
        }

        if (g_sdkReady && g_hasEvent == 0)
        {
            g_hasEvent = 1;
            for (auto& Event : Events::EventsArray)
            {
                if (Event.EventVersion != VersionInfo.FortniteVersion)
                    continue;

                g_hasEvent = 2;
            }
        }

        g_inMatch = g_sdkReady && gsStatus == StartedMatch;
        g_GameMode = (g_sdkReady && UWorld::GetWorld()) ? (AFortGameMode*)UWorld::GetWorld()->AuthorityGameMode : nullptr;

        // a sub page that is no longer available falls back to SERVER
        if (g_tab == 0 && !SubVisible(g_sub))
            g_sub = SubServer;

        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);

        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
        if (ImGui::Begin("Erbium##main", nullptr, flags))
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const float W = ImGui::GetWindowSize().x;
            const float H = ImGui::GetWindowSize().y;

            DrawBackground(dl, wp, W, H);

            TopBar(dl, wp, W);

            ImGui::SetCursorPos(ImVec2(S(kPad), S(kBarH + 16.0f)));
            ImGui::BeginChild("##content", ImVec2(W - S(kPad) * 2.0f, H - S(kBarH + 16.0f + 18.0f)), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            if (g_tab == 0)
            {
                const int picked = SubPills();
                if (picked >= 0)
                    Navigate(0, picked);
                ImGui::Dummy(ImVec2(0, S(4)));

                switch (g_sub)
                {
                case SubServer: PageServer(); break;
                case SubPlaylist: PagePlaylist(); break;
                case SubConsole: PageConsole(); break;
                case SubZones: PageZones(); break;
                case SubEvents: PageEvents(); break;
                case SubSettings: PageSettings(); break;
                }
            }
            else
            {
                PageDump();
            }
            ImGui::EndChild();

            // drag the window by any empty spot of the top bar
            if (ImGui::IsMouseClicked(0) && io.MousePos.y >= 0.0f && io.MousePos.y < S(kBarH) && !ImGui::IsAnyItemHovered() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
            {
                ReleaseCapture();
                SendMessage(g_Hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
        }
        ImGui::End();

        ImGui::Render();
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT hr = g_pSwapChain->Present(1, 0);
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    g_pSwapChain->Release();
    g_pd3dDeviceContext->Release();
    g_pd3dDevice->Release();
    DestroyWindow(hWnd);
    UnregisterClass(wc.lpszClassName, wc.hInstance);
    TerminateProcess(GetCurrentProcess(), 0);
}
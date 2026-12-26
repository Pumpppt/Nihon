#include "NihonGUI.h"
#include "LogoData.h"
#include "../Core/Logger.h"
#include "../Server/GameServer.h"
#include "../Server/ServerConfig.h"
#include "../UE3/SDKDumper.h"
#include "../UE3/UE3Engine.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <d3d11.h>
#include <dwmapi.h>
#include <objbase.h>
#include <string>
#include <vector>
#include <wincodec.h>
#include <windowsx.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "dwmapi.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace NihonGS {

namespace {

UINT g_ResizeWidth = 0, g_ResizeHeight = 0;

ImVec4 Hex(unsigned rgb, float a = 1.0f) {
    return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, a);
}
ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

const ImVec4 kBg         = Hex(0x121214);
const ImVec4 kCard       = Hex(0x1A0D14);
const ImVec4 kFrame      = Hex(0x2D1523);
const ImVec4 kFrameHi    = Hex(0x421E31);
const ImVec4 kPress      = Hex(0x562A41);
const ImVec4 kPressHi    = Hex(0x6E3452);
const ImVec4 kBorder     = Hex(0xFFFFFF, 0.10f);
const ImVec4 kAccent     = Hex(0xE8186D);
const ImVec4 kAccentHi   = Hex(0xF48FB1);
const ImVec4 kAccentLo   = Hex(0xC20745);
const ImVec4 kAccentUp   = Hex(0xF10562);
const ImVec4 kTabIdle    = Hex(0xFDBDCC, 0.62f);
const ImVec4 kTabHover   = Hex(0xFDBDCC, 0.95f);
const ImVec4 kGlass      = Hex(0xFFFFFF, 0.10f);
const ImVec4 kGlassHi    = Hex(0xFFFFFF, 0.16f);
const ImVec4 kGlassDown  = Hex(0xFFFFFF, 0.22f);
const ImVec4 kPillOn     = Hex(0xE8186D, 0.40f);
const ImVec4 kPillOnHi   = Hex(0xE8186D, 0.52f);
const ImVec4 kPillOnDown = Hex(0xE8186D, 0.64f);
const ImVec4 kText       = Hex(0xFFFFFF);
const ImVec4 kDim        = Hex(0xFFFFFF);
const ImVec4 kGood       = Hex(0x3DDC84);
const ImVec4 kWarn       = Hex(0xFFC107);
const ImVec4 kBlue       = Hex(0x4EA1FF);
const ImVec4 kBlueBg     = Hex(0x2563EB, 0.35f);
const ImVec4 kBlueBgHi   = Hex(0x2563EB, 0.50f);
const ImVec4 kOrange     = Hex(0xFF9F43);
const ImVec4 kOrangeBg   = Hex(0xEA580C, 0.35f);
const ImVec4 kOrangeBgHi = Hex(0xEA580C, 0.50f);

constexpr float kW           = 960.0f;
constexpr float kH           = 560.0f;
constexpr float kBarH        = 64.0f;
constexpr float kPad         = 20.0f;
constexpr float kGap         = 14.0f;
constexpr float kTabPt       = 15.0f;
constexpr float kMainTabPt   = 21.0f;
constexpr float kBodyPt      = 16.0f;
constexpr float kSmall       = 12.5f;
constexpr float kWindowAlpha = 0.96f;

bool g_dwmBorder = false;
float g_Radius = 14.0f;
float g_Scale = 1.0f;
float S(float v) { return v * g_Scale; }

HWND g_Hwnd = nullptr;
ImFont* g_reg = nullptr;
ImFont* g_semi = nullptr;

ID3D11ShaderResourceView* g_LogoSRV = nullptr;
int g_LogoW = 0, g_LogoH = 0;

char g_rlLabel[24] = "RL U61";
char g_ueLabel[24] = "UE 3.5";

bool g_sdkReady = false;
bool g_inMatch = false;

const char* kTabs[] = { "MAIN", "DUMP" };
constexpr int kTabCount = 2;

enum Sub {
    SubServer,
    SubArena,
    SubPlaylist,
    SubTeams,
    SubConsole,
    SubSettings,
    SubCount
};
const char* kSubNames[SubCount] = { "SERVER", "ARENA", "PLAYLIST", "TEAMS", "CONSOLE", "SETTINGS" };

int g_tab = 0;
int g_sub = SubServer;
std::vector<int> g_hist = { 0 };
int g_hpos = 0;

int Encode() { return g_tab * 16 + g_sub; }
void Decode(int v) {
    g_tab = v / 16;
    g_sub = v % 16;
}
void Navigate(int tab, int sub) {
    if (tab == g_tab && sub == g_sub)
        return;
    g_hist.resize(static_cast<size_t>(g_hpos) + 1);
    g_tab = tab;
    g_sub = sub;
    g_hist.push_back(Encode());
    ++g_hpos;
}

bool SubVisible(int id) {
    switch (id) {
    case SubConsole: return g_sdkReady;
    default: return true;
    }
}

std::vector<std::string> g_cmdLog;
std::string g_dumpStatus;

void CopyToClipboard(const std::string& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) {
            memcpy(p, text.c_str(), text.size() + 1);
            GlobalUnlock(hg);
        }
        SetClipboardData(CF_TEXT, hg);
    }
    CloseClipboard();
}

void ApplyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = g_Radius;
    s.ChildRounding = 12.0f;
    s.FrameRounding = 8.0f;
    s.PopupRounding = 12.0f;
    s.GrabRounding = 8.0f;
    s.ScrollbarRounding = 8.0f;
    s.WindowBorderSize = g_dwmBorder ? 0.0f : 1.0f;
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
    c[ImGuiCol_TextDisabled] = Hex(0xFFFFFF, 0.50f);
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

ID3D11ShaderResourceView* LoadLogoTexture(ID3D11Device* device, int* outWidth, int* outHeight) {
    *outWidth = 0;
    *outHeight = 0;

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;

    ID3D11ShaderResourceView* srv = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;

    if (SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory((WICInProcPointer)LogoPng, (DWORD)sizeof(LogoPng))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) {
        IWICBitmapFrameDecode* frame = nullptr;
        if (SUCCEEDED(decoder->GetFrame(0, &frame))) {
            IWICFormatConverter* converter = nullptr;
            if (SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                UINT width = 0, height = 0;
                converter->GetSize(&width, &height);

                if (width > 0 && height > 0) {
                    std::vector<unsigned char> rawPixels((size_t)width * height * 4);
                    if (SUCCEEDED(converter->CopyPixels(nullptr, width * 4, (UINT)rawPixels.size(), rawPixels.data()))) {

                        UINT minX = width, minY = height, maxX = 0, maxY = 0;
                        for (UINT y = 0; y < height; ++y) {
                            for (UINT x = 0; x < width; ++x) {
                                if (rawPixels[((size_t)y * width + x) * 4 + 3] > 8) {
                                    if (x < minX) minX = x;
                                    if (y < minY) minY = y;
                                    if (x > maxX) maxX = x;
                                    if (y > maxY) maxY = y;
                                }
                            }
                        }
                        std::vector<unsigned char> pixels;
                        if (maxX >= minX && maxY >= minY) {
                            const UINT cw = maxX - minX + 1;
                            const UINT ch = maxY - minY + 1;
                            pixels.resize((size_t)cw * ch * 4);
                            for (UINT y = 0; y < ch; ++y) {
                                memcpy(&pixels[(size_t)y * cw * 4],
                                       &rawPixels[((size_t)(minY + y) * width + minX) * 4],
                                       (size_t)cw * 4);
                            }
                            width = cw;
                            height = ch;
                        } else {
                            pixels = std::move(rawPixels);
                        }

                        std::vector<std::vector<unsigned char>> levels;
                        std::vector<UINT> lw, lh;
                        levels.push_back(std::move(pixels));
                        lw.push_back(width);
                        lh.push_back(height);
                        while ((lw.back() > 1 || lh.back() > 1) && levels.size() < 8) {
                            const UINT w = lw.back(), h = lh.back();
                            const UINT nw = (std::max)(1u, w / 2), nh = (std::max)(1u, h / 2);
                            const unsigned char* src = levels.back().data();
                            std::vector<unsigned char> next((size_t)nw * nh * 4);
                            for (UINT y = 0; y < nh; ++y) {
                                for (UINT x = 0; x < nw; ++x) {
                                    float r = 0, g = 0, b = 0, a = 0, ur = 0, ug = 0, ub = 0;
                                    for (UINT dy = 0; dy < 2; ++dy) {
                                        for (UINT dx = 0; dx < 2; ++dx) {
                                            const UINT sx = (std::min)(w - 1, x * 2 + dx), sy = (std::min)(h - 1, y * 2 + dy);
                                            const unsigned char* p = src + ((size_t)sy * w + sx) * 4;
                                            const float pa = p[3] / 255.0f;
                                            r += p[0] * pa; g += p[1] * pa; b += p[2] * pa; a += pa;
                                            ur += p[0]; ug += p[1]; ub += p[2];
                                        }
                                    }
                                    unsigned char* o = &next[((size_t)y * nw + x) * 4];
                                    if (a > 0.0001f) {
                                        o[0] = (unsigned char)(r / a + 0.5f);
                                        o[1] = (unsigned char)(g / a + 0.5f);
                                        o[2] = (unsigned char)(b / a + 0.5f);
                                    } else {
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
                        for (size_t i = 0; i < levels.size(); ++i) {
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
                        if (SUCCEEDED(device->CreateTexture2D(&desc, subs.data(), &texture))) {
                            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
                            srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                            srvDesc.Texture2D.MipLevels = (UINT)levels.size();
                            device->CreateShaderResourceView(texture, &srvDesc, &srv);
                            texture->Release();

                            if (srv) {
                                *outWidth = (int)width;
                                *outHeight = (int)height;
                            }
                        }
                    }
                }
            }
            if (converter) converter->Release();
            frame->Release();
        }
    }
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    factory->Release();
    return srv;
}

bool IsWindows11OrNewer() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) return false;
    auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")));
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    return fn && fn(&vi) == 0 && vi.dwBuildNumber >= 22000;
}

bool ApplyRoundedCorners(HWND hWnd, float dpi, float scale) {
    if (IsWindows11OrNewer()) {
        const int roundPref = 2;
        const unsigned borderWhite10 = 0x002B2A2A;
        if (SUCCEEDED(DwmSetWindowAttribute(hWnd, 33, &roundPref, sizeof(roundPref)))) {
            DwmSetWindowAttribute(hWnd, 34, &borderWhite10, sizeof(borderWhite10));
            g_dwmBorder = true;
            g_Radius = 8.0f * dpi / scale;
            return true;
        }
    }

    g_Radius = 14.0f;
    RECT rc;
    if (!GetClientRect(hWnd, &rc)) return false;

    const int d = (int)(g_Radius * scale * 2.0f);
    HRGN region = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, d, d);
    if (region && !SetWindowRgn(hWnd, region, TRUE))
        DeleteObject(region);
    return false;
}

void DrawChevronDown(ImDrawList* dl, ImVec2 c, ImU32 col) {
    const ImVec2 pts[3] = { ImVec2(c.x - S(4.5f), c.y - S(2.0f)), ImVec2(c.x, c.y + S(2.5f)), ImVec2(c.x + S(4.5f), c.y - S(2.0f)) };
    dl->AddPolyline(pts, 3, col, ImDrawFlags_None, S(1.8f));
}

bool Button(const char* label, bool primary, float width = 0.0f) {
    if (primary) {
        ImGui::PushStyleColor(ImGuiCol_Button, kPillOn);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kPillOnHi);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, kPillOnDown);
    }
    const bool clicked = ImGui::Button(label, ImVec2(width, S(34.0f)));
    if (primary)
        ImGui::PopStyleColor(3);
    return clicked;
}

bool Check(const char* label, bool* value) {
    ImGui::PushID(label);
    const float box = S(22.0f);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float h = (std::max)(box, ts.y);
    const ImVec2 p = ImGui::GetCursorScreenPos();

    const bool pressed = ImGui::InvisibleButton("##chk", ImVec2(box + S(10.0f) + ts.x, h));
    if (pressed) *value = !*value;
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a(p.x, p.y + (h - box) * 0.5f);
    const ImVec2 b(a.x + box, a.y + box);
    const float r = S(7.0f);

    dl->AddRectFilled(a, b, ImGui::GetColorU32(held ? kGlassDown : (hovered ? kGlassHi : kGlass)), r);
    if (*value) {
        dl->AddRectFilled(a, b, ImGui::GetColorU32(held ? kAccentLo : (hovered ? kAccentUp : kAccent)), r);
        const ImVec2 tick[3] = { ImVec2(a.x + box * 0.26f, a.y + box * 0.53f), ImVec2(a.x + box * 0.43f, a.y + box * 0.70f), ImVec2(a.x + box * 0.76f, a.y + box * 0.32f) };
        dl->AddPolyline(tick, 3, ImGui::GetColorU32(Hex(0xFFFFFF)), ImDrawFlags_RoundCornersAll, S(2.4f));
    }
    dl->AddRect(a, b, ImGui::GetColorU32(kBorder), r, ImDrawFlags_None, S(1.0f));

    dl->AddText(ImVec2(b.x + S(10.0f), p.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(kText), label);
    ImGui::PopID();
    return pressed;
}

void Row(const char* key, const char* value, const ImVec4* color = nullptr) {
    ImGui::TextColored(kDim, "%s", key);
    ImGui::SameLine(S(120.0f));
    if (color) ImGui::PushStyleColor(ImGuiCol_Text, *color);
    ImGui::TextWrapped("%s", value);
    if (color) ImGui::PopStyleColor();
}

void Hint(const char* text) {
    ImGui::PushFont(g_reg, kSmall);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(kDim, "%s", text);
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
}

void Label(const char* text) {
    ImGui::TextColored(kDim, "%s", text);
}

void BeginCard(const char* id, const char* title, ImVec2 size, bool fit = false) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kGlass);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(18), S(16)));
    if (fit) size.y = 0.0f;
    ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders | (fit ? ImGuiChildFlags_AutoResizeY : 0), ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PushFont(g_semi, 14.5f);
    ImGui::TextColored(kDim, "%s", title);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, S(2)));
}
void EndCard() { ImGui::EndChild(); }

int SubPills() {
    int clicked = -1;
    ImGui::PushFont(g_semi, 15.5f);
    bool first = true;
    for (int i = 0; i < SubCount; ++i) {
        if (!SubVisible(i)) continue;
        if (!first) ImGui::SameLine(0, S(8));
        first = false;

        const bool active = (i == g_sub);
        ImGui::PushStyleColor(ImGuiCol_Button, active ? kPillOn : kGlass);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? kPillOnHi : kGlassHi);
        ImGui::PushStyleColor(ImGuiCol_Text, active ? Hex(0xFFFFFF) : kTabIdle);
        if (ImGui::Button(kSubNames[i], ImVec2(S(112.0f), S(34.0f))) && !active)
            clicked = i;
        ImGui::PopStyleColor(3);

        if (active) {
            const ImVec2 a = ImGui::GetItemRectMin();
            const ImVec2 b = ImGui::GetItemRectMax();
            const float cx = std::round((a.x + b.x) * 0.5f);
            const float hw = std::round(S(16.0f));
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(cx - hw, std::round(b.y)),
                ImVec2(cx + hw, std::round(b.y) + std::round(S(2.0f))),
                U32(kAccent), S(1.0f));
        }
    }
    ImGui::PopFont();
    return clicked;
}

struct MeshBlob {
    float u, v;
    float sigma;
    float strength;
    unsigned rgb;
};

const MeshBlob kMesh[] = {
    { 0.90f, 0.55f, 0.22f, 0.85f, 0xFDBDCC },
    { 0.80f, 0.15f, 0.20f, 0.80f, 0xF10562 },
    { 0.08f, 0.40f, 0.20f, 0.75f, 0xE365A2 },
    { 0.12f, 0.00f, 0.20f, 0.75f, 0xC20745 },
    { 0.48f, 0.05f, 0.20f, 0.70f, 0xE8186D },
    { 0.30f, 0.86f, 0.22f, 0.90f, 0xE8186D },
    { 0.04f, 1.02f, 0.18f, 0.85f, 0xF28DAD },
    { 0.62f, 1.02f, 0.22f, 0.80f, 0xC20745 },
    { 1.00f, 1.00f, 0.15f, 0.70f, 0xE365A2 },
};

float SRGBToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float LinearToSRGB(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }
float Gauss(float u, float v, float cu, float cv, float sigma) {
    const float du = u - cu, dv = v - cv;
    return std::exp(-(du * du + dv * dv) / (2.0f * sigma * sigma));
}

ImVec4 MeshAt(float u, float v) {
    const ImVec4 base = Hex(0x121214);
    const float bl[3] = { SRGBToLinear(base.x), SRGBToLinear(base.y), SRGBToLinear(base.z) };

    const float wu = u + 0.055f * std::sin(6.2831853f * (v * 1.15f + 0.10f));
    const float wv = v + 0.055f * std::sin(6.2831853f * (u * 0.95f + 0.30f));

    float r = 0, g = 0, b = 0, wsum = 0;
    for (const MeshBlob& blob : kMesh) {
        const float w = blob.strength * Gauss(wu, wv, blob.u, blob.v, blob.sigma);
        const ImVec4 c = Hex(blob.rgb);
        r += SRGBToLinear(c.x) * w;
        g += SRGBToLinear(c.y) * w;
        b += SRGBToLinear(c.z) * w;
        wsum += w;
    }

    const float k = 0.88f;
    ImVec4 out = base;
    if (wsum > 1e-12f) {
        out.x = LinearToSRGB(bl[0] + (r / wsum - bl[0]) * k);
        out.y = LinearToSRGB(bl[1] + (g / wsum - bl[1]) * k);
        out.z = LinearToSRGB(bl[2] + (b / wsum - bl[2]) * k);
    }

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

uint32_t Hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

constexpr float kBgBlackLayer = 0.40f;
constexpr float kBgWhiteLayer = 0.10f;

ID3D11Device* g_bgDevice = nullptr;
ID3D11ShaderResourceView* g_bgSRV = nullptr;
float g_bgW = 0.0f, g_bgH = 0.0f;

void BuildBackground(float W, float H) {
    g_bgW = W;
    g_bgH = H;
    if (g_bgSRV) {
        g_bgSRV->Release();
        g_bgSRV = nullptr;
    }
    if (!g_bgDevice) return;

    const int tw = (std::max)(1, (int)std::ceil(W));
    const int th = (std::max)(1, (int)std::ceil(H));

    constexpr int cell = 4;
    const int gw = tw / cell + 2, gh = th / cell + 2;
    std::vector<float> field((size_t)gw * gh * 3);
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            const ImVec4 c = MeshAt((std::min)(1.0f, (float)(gx * cell) / (float)tw), (std::min)(1.0f, (float)(gy * cell) / (float)th));
            float* f = &field[((size_t)gy * gw + gx) * 3];
            f[0] = c.x;
            f[1] = c.y;
            f[2] = c.z;
        }
    }

    std::vector<uint32_t> pixels((size_t)tw * th);
    for (int y = 0; y < th; ++y) {
        const float fy = (float)y / cell;
        const int iy = (int)fy;
        const float ty = fy - (float)iy;
        for (int x = 0; x < tw; ++x) {
            const float fx = (float)x / cell;
            const int ix = (int)fx;
            const float tx = fx - (float)ix;

            const float* f00 = &field[((size_t)iy * gw + ix) * 3];
            const float* f10 = f00 + 3;
            const float* f01 = f00 + (size_t)gw * 3;
            const float* f11 = f01 + 3;

            const uint32_t h = Hash2(x, y);
            const float n = ((float)(h & 0xFFFF) / 65536.0f + (float)(h >> 16) / 65536.0f - 1.0f) / 255.0f;

            uint32_t ch[3];
            for (int i = 0; i < 3; ++i) {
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
    if (SUCCEEDED(g_bgDevice->CreateTexture2D(&desc, &sub, &texture))) {
        g_bgDevice->CreateShaderResourceView(texture, nullptr, &g_bgSRV);
        texture->Release();
    }
}

void DrawBackground(ImDrawList* dl, ImVec2 wp, float W, float H) {
    if (W != g_bgW || H != g_bgH)
        BuildBackground(W, H);

    const ImVec2 br(wp.x + W, wp.y + H);

    if (g_bgSRV)
        dl->AddImage((ImTextureID)(uintptr_t)g_bgSRV, wp, br);
    else
        dl->AddRectFilled(wp, br, U32(kBg));

    dl->AddRectFilled(wp, br, U32(ImVec4(0.0f, 0.0f, 0.0f, kBgBlackLayer)));
    dl->AddRectFilled(wp, br, U32(ImVec4(1.0f, 1.0f, 1.0f, kBgWhiteLayer)));
}

void TopBar(ImDrawList* dl, ImVec2 wp, float W) {
    const float lh = std::round(S(32.0f));
    float lw = std::round(lh * 3.8f);
    if (g_LogoSRV && g_LogoW > 0 && g_LogoH > 0) {
        lw = std::round(lh * (float)g_LogoW / (float)g_LogoH);
        const ImVec2 lmin(std::round(wp.x + S(22.0f)), std::round(wp.y + S(kBarH) * 0.5f - lh * LogoTextCenterY));
        dl->AddImage((ImTextureID)(uintptr_t)g_LogoSRV, lmin, ImVec2(lmin.x + lw, lmin.y + lh));
    }
    ImGui::SetCursorPos(ImVec2(S(16), S(12)));
    ImGui::InvisibleButton("##logo", ImVec2(lw + S(40.0f), S(40)));
    const bool logoHover = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked())
        ImGui::OpenPopup("##logomenu");
    DrawChevronDown(dl, ImVec2(wp.x + S(22.0f) + lw + S(16.0f), wp.y + std::round(S(kBarH) * 0.5f)), U32(logoHover ? kText : kDim));

    ImGui::SetNextWindowPos(ImVec2(wp.x + S(16.0f), wp.y + S(58.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), S(8)));
    if (ImGui::BeginPopup("##logomenu")) {
        ImGui::TextColored(kDim, "Nihon");
        ImGui::TextColored(kDim, "%s   %s", g_rlLabel, g_ueLabel);
        ImGui::Separator();
        if (ImGui::Selectable("Minimize"))
            ShowWindow(g_Hwnd, SW_MINIMIZE);
        if (ImGui::Selectable("Close"))
            PostQuitMessage(0);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();

    float x = S(22.0f) + lw + S(50.0f) + S(26.0f);
    for (int i = 0; i < kTabCount; ++i) {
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
        if (active) {
            const float uy = std::round(tp.y + ts.y + S(2.5f));
            dl->AddRectFilled(ImVec2(tp.x, uy), ImVec2(tp.x + std::round(ts.x), uy + std::round(S(2.5f))), U32(kAccent), S(1.5f));
        }
        x += ts.x + S(34.0f);
    }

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
        if (isClose) {
            const float r = S(4.5f);
            dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), U32(kText), S(1.6f));
            dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x - r, c.y + r), U32(kText), S(1.6f));
        } else {
            dl->AddRectFilled(ImVec2(c.x - S(5.0f), c.y - S(0.8f)), ImVec2(c.x + S(5.0f), c.y + S(0.8f)), U32(kText), S(0.8f));
        }
        return clicked;
    };
    if (winButton("##minbtn", minX, false))
        ShowWindow(g_Hwnd, SW_MINIMIZE);
    if (winButton("##closebtn", closeX, true))
        PostQuitMessage(0);

    char ver[64];
    sprintf_s(ver, "%s    %s", g_rlLabel, g_ueLabel);
    const ImVec2 vs = g_reg->CalcTextSizeA(S(kSmall + 1.0f), FLT_MAX, 0.0f, ver);
    dl->AddText(g_reg, S(kSmall + 1.0f), ImVec2(wp.x + minX - S(20.0f) - vs.x, std::round(wp.y + (S(kBarH) - vs.y) * 0.5f)), U32(kAccentHi), ver);

    dl->AddLine(ImVec2(wp.x + 1.0f, wp.y + S(kBarH) - 0.5f), ImVec2(wp.x + W - 1.0f, wp.y + S(kBarH) - 0.5f), U32(kBorder), 1.0f);
}

void PageServer() {
    auto& cfg = GameServer::Settings();
    const auto& cat = GameServer::Catalog();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float controlsW = std::clamp(avail.x * 0.36f, S(300.0f), S(380.0f));
    const float wl = avail.x - S(kGap) - controlsW;

    std::string arenaLabel = (cfg.CustomMap[0] != '\0')
        ? std::string(cfg.CustomMap)
        : ((cfg.ArenaIndex >= 0 && cfg.ArenaIndex < (int)cat.Arenas.size()) ? cat.Arenas[cfg.ArenaIndex].DisplayName : "-");
    std::string playlistLabel = (cfg.PlaylistIndex >= 0 && cfg.PlaylistIndex < (int)cat.Playlists.size())
        ? cat.Playlists[cfg.PlaylistIndex].DisplayName : "-";
    char teamLabel[16];
    sprintf_s(teamLabel, "%dv%d", cfg.TeamSize, cfg.TeamSize);
    const std::string joinCmd = (cfg.Port == 7777)
        ? "open 127.0.0.1"
        : ("open 127.0.0.1:" + std::to_string(cfg.Port));

    BeginCard("##status", "STATUS", ImVec2(wl, 0), true);
    {
        const ServerState st = GameServer::State();
        const char* state = !g_sdkReady ? "initializing" : (st == ServerState::Listening ? "listening" : "ready");
        const ImVec4* stateCol = !g_sdkReady ? &kWarn : (st == ServerState::Listening ? &kGood : &kAccentHi);
        Row("State", state, stateCol);
        Row("Arena", arenaLabel.c_str());
        Row("Playlist", playlistLabel.c_str());
        Row("Team Size", teamLabel);
        Row("Port", std::to_string(cfg.Port).c_str());
        if (st == ServerState::Listening) {
            Row("Connect", joinCmd.c_str(), &kGood);
        }
    }
    EndCard();
    ImGui::SameLine(0, S(kGap));

    BeginCard("##controls", "CONTROLS", ImVec2(0, 0), true);
    {
        const float full = ImGui::GetContentRegionAvail().x;
        if (!g_sdkReady) {
            ImGui::BeginDisabled();
            Button("Initializing...", true, full);
            ImGui::EndDisabled();
        } else if (GameServer::State() != ServerState::Listening) {
            if (Button("Play", true, full)) {
                GameServer::StartMatch();
            }
            if (Button("Arena", false, full)) {
                Navigate(0, SubArena);
            }
            if (Button("Playlist", false, full)) {
                Navigate(0, SubPlaylist);
            }
        } else {
            if (Button("Force Start", true, full)) {
                GameServer::ForceStartMatch();
            }
            if (Button("Restart", false, full)) {
                GameServer::RestartMatch();
            }
            if (Button("Stop", false, full)) {
                GameServer::ReturnToMenu();
            }
            if (Button("Copy Join", false, full)) {
                CopyToClipboard(joinCmd);
            }
        }
    }
    EndCard();
}

void PageArena() {
    auto& cfg = GameServer::Settings();
    const auto& cat = GameServer::Catalog();
    static char filter[128] = "";

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float wl = std::floor((avail.x - S(kGap)) * 0.62f);

    BeginCard("##arenas", "ARENA", ImVec2(wl, avail.y));
    {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##arena_filter", "Search...", filter, sizeof(filter));
        ImGui::Dummy(ImVec2(0, S(4)));

        std::string f = filter;
        std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return (char)std::tolower(c); });

        ImGui::BeginChild("##arena_list", ImVec2(0, 0), 0);
        for (int i = 0; i < (int)cat.Arenas.size(); ++i) {
            std::string hay = cat.Arenas[i].DisplayName + " " + cat.Arenas[i].MapName;
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (!f.empty() && hay.find(f) == std::string::npos) continue;

            const bool selected = (cfg.ArenaIndex == i && cfg.CustomMap[0] == '\0');
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Header, kPillOn);
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kPillOnHi);
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, kPillOnDown);
            }
            char rowLabel[192];
            sprintf_s(rowLabel, "%s  (%s)##arena_%d", cat.Arenas[i].DisplayName.c_str(), cat.Arenas[i].MapName.c_str(), i);
            if (ImGui::Selectable(rowLabel, selected, 0, ImVec2(0, S(28.0f)))) {
                cfg.ArenaIndex = i;
                cfg.CustomMap[0] = '\0';
            }
            if (selected) ImGui::PopStyleColor(3);
        }
        ImGui::EndChild();
    }
    EndCard();
    ImGui::SameLine(0, S(kGap));

    BeginCard("##arena_cfg", "SELECTED", ImVec2(0, 0), true);
    {
        const float full = ImGui::GetContentRegionAvail().x;
        const bool hasArena = (cfg.ArenaIndex >= 0 && cfg.ArenaIndex < (int)cat.Arenas.size());
        const char* arenaName = (cfg.CustomMap[0] != '\0') ? cfg.CustomMap : (hasArena ? cat.Arenas[cfg.ArenaIndex].DisplayName.c_str() : "-");
        const char* mapId = (cfg.CustomMap[0] != '\0') ? cfg.CustomMap : (hasArena ? cat.Arenas[cfg.ArenaIndex].MapName.c_str() : "-");
        const char* plName = (cfg.PlaylistIndex >= 0 && cfg.PlaylistIndex < (int)cat.Playlists.size()) ? cat.Playlists[cfg.PlaylistIndex].DisplayName.c_str() : "-";
        char tsBuf[16];
        sprintf_s(tsBuf, "%dv%d", cfg.TeamSize, cfg.TeamSize);

        Row("Arena", arenaName);
        Row("Map", mapId, &kAccentHi);
        Row("Playlist", plName);
        Row("Team Size", tsBuf);

        ImGui::Dummy(ImVec2(0, S(4)));
        ImGui::SetNextItemWidth(full);
        ImGui::InputTextWithHint("##custom_map", "Custom map...", cfg.CustomMap, sizeof(cfg.CustomMap));

        ImGui::Dummy(ImVec2(0, S(6)));
        if (!g_sdkReady) ImGui::BeginDisabled();
        if (Button("Play", true, full)) {
            GameServer::StartMatch();
            Navigate(0, SubServer);
        }
        if (!g_sdkReady) ImGui::EndDisabled();
    }
    EndCard();
}

void PagePlaylist() {
    auto& cfg = GameServer::Settings();
    const auto& cat = GameServer::Catalog();
    static char plFilter[128] = "";
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float wl = std::floor((avail.x - S(kGap)) * 0.56f);

    BeginCard("##playlists", "PLAYLIST", ImVec2(wl, avail.y));
    {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##pl_filter", "Search...", plFilter, sizeof(plFilter));
        ImGui::Dummy(ImVec2(0, S(4)));

        std::string f = plFilter;
        std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return (char)std::tolower(c); });

        ImGui::BeginChild("##pl_list", ImVec2(0, 0), 0);
        for (int i = 0; i < (int)cat.Playlists.size(); ++i) {
            const auto& pl = cat.Playlists[i];
            std::string hay = pl.DisplayName + " " + std::to_string(pl.PlaylistId);
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (!f.empty() && hay.find(f) == std::string::npos) continue;

            const bool selected = (cfg.PlaylistIndex == i);
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Header, kPillOn);
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kPillOnHi);
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, kPillOnDown);
            }
            char rowLabel[256];
            const int perTeam = std::clamp(pl.PlayerCount / 2, 1, 4);
            sprintf_s(rowLabel, "%s  (%dv%d %s) [%d]##pl_%d",
                      pl.DisplayName.c_str(), perTeam, perTeam, pl.IsRanked ? "Ranked" : "Casual", pl.PlaylistId, i);
            if (ImGui::Selectable(rowLabel, selected, 0, ImVec2(0, S(30.0f)))) {
                cfg.PlaylistIndex = i;
                cfg.TeamSize = perTeam;
                cfg.Ranked = pl.IsRanked;
            }
            if (selected) ImGui::PopStyleColor(3);
        }
        ImGui::EndChild();
    }
    EndCard();
    ImGui::SameLine(0, S(kGap));

    BeginCard("##pl_cfg", "OPTIONS", ImVec2(0, 0), true);
    {
        const float full = ImGui::GetContentRegionAvail().x;
        if (cfg.PlaylistIndex >= 0 && cfg.PlaylistIndex < (int)cat.Playlists.size()) {
            const auto& curPl = cat.Playlists[cfg.PlaylistIndex];
            Row("Playlist", curPl.DisplayName.c_str(), &kAccentHi);
            Row("Mode", curPl.GameClass.c_str());
            if (!curPl.DefaultMap.empty()) {
                Row("Map", curPl.DefaultMap.c_str());
            }
            if (!curPl.Description.empty()) {
                ImGui::Dummy(ImVec2(0, S(2)));
                Hint(curPl.Description.c_str());
            }
            ImGui::Dummy(ImVec2(0, S(4)));
        }

        Label("Team Size");
        ImGui::SetNextItemWidth(full);
        char tsBuf[16];
        sprintf_s(tsBuf, "%dv%d", cfg.TeamSize, cfg.TeamSize);
        if (ImGui::BeginCombo("##teamsize", tsBuf)) {
            for (int t = 1; t <= 4; ++t) {
                char opt[16];
                sprintf_s(opt, "%dv%d", t, t);
                if (ImGui::Selectable(opt, cfg.TeamSize == t)) cfg.TeamSize = t;
            }
            ImGui::EndCombo();
        }

        ImGui::Dummy(ImVec2(0, S(4)));
        Check("Ranked", &cfg.Ranked);
        Check("Start with 1 player", &cfg.StartWithOnePlayer);
        Check("Fill with AI", &cfg.FillWithAI);

        ImGui::Dummy(ImVec2(0, S(6)));
        if (!g_sdkReady) ImGui::BeginDisabled();
        if (Button("Play", true, full)) {
            GameServer::StartMatch();
            Navigate(0, SubServer);
        }
        if (!g_sdkReady) ImGui::EndDisabled();
    }
    EndCard();
}

void PageTeams() {
    auto& cfg = GameServer::Settings();
    const MatchTeamsSnapshot snap = GameServer::GetTeamsSnapshot();
    const ImVec2 avail = ImGui::GetContentRegionAvail();

    static uintptr_t s_RenamingPri = 0;
    static char s_RenameBuf[64] = "";

    // Top control bar: Pre-match Player Team selection & Bot Username rename
    BeginCard("##teams_top", "TEAM & BOT CONTROLS", ImVec2(avail.x, 0), true);
    {
        const float halfW = std::floor((ImGui::GetContentRegionAvail().x - S(kGap)) * 0.5f);

        // Left: Choose which team the player joins (before or during match)
        ImGui::BeginGroup();
        Label("Player Team (Pre-Match / Auto-Assign)");
        auto teamPill = [&](const char* label, int val, const ImVec4& colOn, const ImVec4& colHi) {
            const bool active = (cfg.PreferredTeam == val);
            ImGui::PushStyleColor(ImGuiCol_Button, active ? colOn : kGlass);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? colHi : kGlassHi);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, active ? colHi : kGlassDown);
            if (ImGui::Button(label, ImVec2(S(96.0f), S(32.0f)))) {
                cfg.PreferredTeam = val;
            }
            ImGui::PopStyleColor(3);
        };
        teamPill("Auto", -1, kPillOn, kPillOnHi);
        ImGui::SameLine(0, S(6));
        teamPill("Blue", 0, kBlueBg, kBlueBgHi);
        ImGui::SameLine(0, S(6));
        teamPill("Orange", 1, kOrangeBg, kOrangeBgHi);
        ImGui::EndGroup();

        ImGui::SameLine(halfW + S(kGap));

        // Right: Bot username rename control
        ImGui::BeginGroup();
        Label("Bot Username");
        const float rightAvail = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth((std::max)(S(120.0f), rightAvail - S(132.0f)));
        const bool enterBot = ImGui::InputTextWithHint("##bot_name_global", "Custom bot name...", cfg.DefaultBotName, sizeof(cfg.DefaultBotName), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0, S(6));
        if (!snap.InMatch || cfg.DefaultBotName[0] == '\0') ImGui::BeginDisabled();
        if ((enterBot || Button("Rename Bots", true, S(124.0f))) && cfg.DefaultBotName[0] != '\0' && snap.InMatch) {
            GameServer::RenameAllBots(cfg.DefaultBotName);
        }
        if (!snap.InMatch || cfg.DefaultBotName[0] == '\0') ImGui::EndDisabled();
        ImGui::EndGroup();
    }
    EndCard();

    ImGui::Dummy(ImVec2(0, S(6)));

    // Side-by-side Blue (Team 0) and Orange (Team 1) cards
    const ImVec2 rem = ImGui::GetContentRegionAvail();
    const float cardW = std::floor((rem.x - S(kGap)) * 0.5f);

    auto drawTeamCard = [&](const char* cardId, int teamIdx, const std::string& teamName, int score,
                            const ImVec4& accentCol, const ImVec4& btnBg, const ImVec4& btnHi) {
        char titleBuf[96];
        sprintf_s(titleBuf, "%s  —  SCORE: %d", teamName.c_str(), score);

        BeginCard(cardId, titleBuf, ImVec2(teamIdx == 0 ? cardW : 0.0f, rem.y));
        {
            // Goal controls (only enabled after match has started)
            const bool canAddGoals = snap.InMatch && snap.MatchStarted;
            if (!canAddGoals) ImGui::BeginDisabled();
            ImGui::PushStyleColor(ImGuiCol_Button, btnBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, btnHi);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, btnHi);
            if (ImGui::Button("+1 Goal", ImVec2(S(105.0f), S(30.0f)))) {
                GameServer::AddTeamGoal(teamIdx, 1);
            }
            ImGui::PopStyleColor(3);
            ImGui::SameLine(0, S(6));
            if (ImGui::Button("-1", ImVec2(S(46.0f), S(30.0f)))) {
                GameServer::AddTeamGoal(teamIdx, -1);
            }
            if (!canAddGoals) {
                ImGui::EndDisabled();
                ImGui::SameLine(0, S(10));
                Hint(snap.InMatch ? "Waiting for kickoff..." : "Start match to add goals");
            }

            ImGui::Dummy(ImVec2(0, S(6)));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, S(4)));

            ImGui::BeginChild(teamIdx == 0 ? "##blue_roster" : "##orange_roster", ImVec2(0, 0), 0);
            int count = 0;
            for (const auto& p : snap.Players) {
                if (p.TeamIndex != teamIdx) continue;
                ++count;

                ImGui::PushID(static_cast<int>(p.PriPtr & 0x7FFFFFFF));
                if (p.IsBot) {
                    ImGui::TextColored(kWarn, "[BOT]");
                    ImGui::SameLine(0, S(6));
                }
                ImGui::TextColored(accentCol, "%s", p.Name.c_str());

                const float rightEdge = ImGui::GetContentRegionAvail().x;
                const float moveW = S(78.0f);
                const float renW = p.IsBot ? S(72.0f) : 0.0f;
                const float totalBtns = moveW + (p.IsBot ? (renW + S(6.0f)) : 0.0f);
                ImGui::SameLine((std::max)(ImGui::GetCursorPosX() + S(8.0f), rightEdge - totalBtns));

                if (p.IsBot) {
                    if (ImGui::Button("Rename", ImVec2(renW, S(26.0f)))) {
                        s_RenamingPri = p.PriPtr;
                        strncpy_s(s_RenameBuf, p.Name.c_str(), sizeof(s_RenameBuf) - 1);
                    }
                    ImGui::SameLine(0, S(6));
                }

                const int otherTeam = (teamIdx == 0) ? 1 : 0;
                if (ImGui::Button(otherTeam == 0 ? "-> Blue" : "-> Orange", ImVec2(moveW, S(26.0f)))) {
                    GameServer::SetPlayerTeam(p.PriPtr, otherTeam);
                }

                // Inline bot rename editor when this bot is selected
                if (p.IsBot && s_RenamingPri == p.PriPtr) {
                    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - S(130.0f));
                    const bool enter = ImGui::InputTextWithHint("##bot_ren_in", "New bot name...", s_RenameBuf, sizeof(s_RenameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                    ImGui::SameLine(0, S(6));
                    if ((enter || ImGui::Button("Save", ImVec2(S(58.0f), S(26.0f)))) && s_RenameBuf[0] != '\0') {
                        GameServer::RenameBot(p.PriPtr, s_RenameBuf);
                        s_RenamingPri = 0;
                    }
                    ImGui::SameLine(0, S(4));
                    if (ImGui::Button("X", ImVec2(S(30.0f), S(26.0f)))) {
                        s_RenamingPri = 0;
                    }
                }
                ImGui::PopID();
            }

            if (count == 0) {
                if (!snap.InMatch) {
                    if (cfg.PreferredTeam == teamIdx) {
                        ImGui::TextColored(accentCol, "You (assigned on join)");
                    } else {
                        Hint("No players yet (match not started)");
                    }
                } else {
                    Hint("Empty");
                }
            }

            // Show unassigned/spectating players on the Blue card bottom so they can be placed on either team
            if (teamIdx == 0) {
                bool hasUnassigned = false;
                for (const auto& p : snap.Players) {
                    if (p.TeamIndex != 0 && p.TeamIndex != 1) {
                        if (!hasUnassigned) {
                            ImGui::Dummy(ImVec2(0, S(8)));
                            ImGui::Separator();
                            Label("Unassigned / Spectating");
                            hasUnassigned = true;
                        }
                        ImGui::PushID(static_cast<int>(p.PriPtr & 0x7FFFFFFF));
                        ImGui::TextUnformatted(p.Name.c_str());
                        ImGui::SameLine();
                        if (ImGui::Button("Blue", ImVec2(S(54.0f), S(24.0f)))) {
                            GameServer::SetPlayerTeam(p.PriPtr, 0);
                        }
                        ImGui::SameLine(0, S(4));
                        if (ImGui::Button("Orange", ImVec2(S(64.0f), S(24.0f)))) {
                            GameServer::SetPlayerTeam(p.PriPtr, 1);
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
        }
        EndCard();
    };

    drawTeamCard("##team_blue", 0, snap.BlueName.empty() ? "BLUE" : snap.BlueName, snap.BlueScore, kBlue, kBlueBg, kBlueBgHi);
    ImGui::SameLine(0, S(kGap));
    drawTeamCard("##team_orange", 1, snap.OrangeName.empty() ? "ORANGE" : snap.OrangeName, snap.OrangeScore, kOrange, kOrangeBg, kOrangeBgHi);
}

void PageConsole() {
    static char cmdBuf[512] = "";
    const ImVec2 avail = ImGui::GetContentRegionAvail();

    BeginCard("##console", "CONSOLE", ImVec2(avail.x, avail.y));
    {
        const float barH = S(42.0f);
        ImGui::BeginChild("##cmd_log", ImVec2(0, -barH), 0);
        for (const auto& line : g_cmdLog) {
            ImGui::TextUnformatted(line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
            ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - S(104.0f));
        const bool enter = ImGui::InputTextWithHint("##cmd_in", "Command...", cmdBuf, sizeof(cmdBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0, S(8));
        if ((enter || Button("Run", true, S(96.0f))) && cmdBuf[0] != '\0') {
            std::string c = cmdBuf;
            g_cmdLog.push_back("> " + c);
            GameServer::QueueCommandUtf8(c);
            cmdBuf[0] = '\0';
        }
    }
    EndCard();
}

void PageSettings() {
    auto& cfg = GameServer::Settings();
    auto& cat = GameServer::Catalog();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float wl = std::floor((avail.x - S(kGap)) * 0.48f);

    BeginCard("##net_settings", "SERVER", ImVec2(wl, 0), true);
    {
        const float full = ImGui::GetContentRegionAvail().x;
        Label("Port");
        ImGui::SetNextItemWidth(full);
        ImGui::InputInt("##port", &cfg.Port);
        if (cfg.Port < 1024) cfg.Port = 1024;
        if (cfg.Port > 65535) cfg.Port = 65535;

        Label("Max Connections");
        ImGui::SetNextItemWidth(full);
        ImGui::SliderInt("##maxconn", &cfg.MaxConnections, 2, 16);

        Label("Password");
        ImGui::SetNextItemWidth(full);
        ImGui::InputTextWithHint("##pw", "None", cfg.Password, sizeof(cfg.Password));

        ImGui::Dummy(ImVec2(0, S(4)));
        static float slomo = 1.0f;
        Label("Slomo");
        ImGui::SetNextItemWidth(full - S(90.0f));
        ImGui::SliderFloat("##slomo", &slomo, 0.1f, 2.0f, "%.2fx");
        ImGui::SameLine(0, S(8));
        if (Button("Apply", false, S(82.0f))) {
            char cmd[64];
            sprintf_s(cmd, "slomo %.2f", slomo);
            GameServer::QueueCommandUtf8(cmd);
        }

        ImGui::Dummy(ImVec2(0, S(4)));
        Check("Dedicated Host", &cfg.HeadlessHost);
    }
    EndCard();
    ImGui::SameLine(0, S(kGap));

    BeginCard("##mutators", "MUTATORS", ImVec2(0, avail.y));
    {
        const float full = ImGui::GetContentRegionAvail().x;
        ImGui::BeginChild("##mut_list", ImVec2(0, 0), 0);
        for (size_t i = 0; i < cat.Mutators.size(); ++i) {
            auto& m = cat.Mutators[i];
            if (m.Options.empty()) continue;
            Label(m.Name.c_str());
            ImGui::SetNextItemWidth(full - S(10.0f));
            char cid[64];
            sprintf_s(cid, "##mut_%zu", i);
            if (ImGui::BeginCombo(cid, m.Options[m.SelectedIndex].Label.c_str())) {
                for (int j = 0; j < (int)m.Options.size(); ++j) {
                    if (ImGui::Selectable(m.Options[j].Label.c_str(), m.SelectedIndex == j)) {
                        m.SelectedIndex = j;
                    }
                }
                ImGui::EndCombo();
            }
        }
        ImGui::EndChild();
    }
    EndCard();
}

void PageDump() {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    BeginCard("##dump", "SDK DUMP", ImVec2(avail.x, 0), true);
    {
        if (!g_sdkReady) {
            Hint("Initializing...");
        } else {
            char countBuf[64];
            sprintf_s(countBuf, "%d", UE3::Engine::GetObjectCount());
            Row("GObjects", countBuf);
            sprintf_s(countBuf, "%d", UE3::Engine::GetNameCount());
            Row("GNames", countBuf);

            ImGui::Dummy(ImVec2(0, S(6)));
            if (Button("Dump CppSDK", true, S(180.0f))) {
                auto r = UE3::SDKDumper::DumpCppSDK("C:\\Users\\6ril95\\source\\repos\\Nihon\\Nihon\\Windows\\NihonGameserver\\RocketLeague\\CppSDK");
                g_dumpStatus = "CppSDK dumped: " + std::to_string(r.Packages) + " pkgs, " +
                               std::to_string(r.Classes) + " classes, " +
                               std::to_string(r.Structs) + " structs, " +
                               std::to_string(r.Functions) + " funcs -> " + r.OutputDir;
            }
            ImGui::SameLine(0, S(10));
            if (Button("Dump Objects", false, S(160.0f))) {
                int n = UE3::Engine::DumpObjects("DumpedObjects.txt");
                g_dumpStatus = "Dumped " + std::to_string(n) + " objects to DumpedObjects.txt";
            }
            ImGui::SameLine(0, S(10));
            if (Button("Dump Classes", false, S(160.0f))) {
                int n = UE3::Engine::DumpClasses("DumpedClasses.txt");
                g_dumpStatus = "Dumped " + std::to_string(n) + " classes to DumpedClasses.txt";
            }

            if (!g_dumpStatus.empty()) {
                ImGui::Dummy(ImVec2(0, S(6)));
                ImGui::TextColored(kGood, "%s", g_dumpStatus.c_str());
            }
        }
    }
    EndCard();
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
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

}

void NihonGUI::Start(HMODULE) {
    if (s_Running) return;
    s_Running = true;
    s_Thread = CreateThread(nullptr, 0, &NihonGUI::GuiThread, nullptr, 0, nullptr);
}

void NihonGUI::Stop() {
    s_Running = false;
    if (g_Hwnd) {
        PostMessageW(g_Hwnd, WM_CLOSE, 0, 0);
    }
    if (s_Thread) {
        WaitForSingleObject(s_Thread, 2000);
        CloseHandle(s_Thread);
        s_Thread = nullptr;
    }
}

DWORD WINAPI NihonGUI::GuiThread(LPVOID) {
    ImGui_ImplWin32_EnableDpiAwareness();
    const float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    RECT work{ 0, 0, 1920, 1080 };
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
    const float workW = (float)(work.right - work.left);
    const float workH = (float)(work.bottom - work.top);
    const float fit = (std::min)(1.0f, (std::min)(0.92f * workW / (kW * dpi), 0.92f * workH / (kH * dpi)));
    g_Scale = dpi * fit;

    const int winW = (int)(kW * g_Scale);
    const int winH = (int)(kH * g_Scale);

    WNDCLASSW wc{};
    wc.lpszClassName = L"NihonRLGSWC";
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&wc);

    HWND hWnd = CreateWindowW(
        wc.lpszClassName, L"Nihon", WS_POPUP,
        work.left + ((int)workW - winW) / 2,
        work.top + ((int)workH - winH) / 2,
        winW, winH,
        nullptr, nullptr, wc.hInstance, nullptr
    );
    g_Hwnd = hWnd;
    ApplyRoundedCorners(hWnd, dpi, g_Scale);

    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, GetWindowLongPtrW(hWnd, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(hWnd, 0, (BYTE)(kWindowAlpha * 255.0f), LWA_ALPHA);

    IDXGISwapChain* g_pSwapChain = nullptr;
    ID3D11Device* g_pd3dDevice = nullptr;
    ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;

    DXGI_SWAP_CHAIN_DESC sd{};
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

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK) {
        Logger::Error("D3D11CreateDeviceAndSwapChain failed: 0x%08X", static_cast<unsigned>(res));
        return 0;
    }

    ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
    ID3D11Texture2D* pBackBuffer = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();

    ShowWindow(hWnd, SW_SHOWDEFAULT);
    UpdateWindow(hWnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    g_reg = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", kBodyPt);
    g_semi = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", kTabPt);
    if (!g_reg) g_reg = io.Fonts->AddFontDefault();
    if (!g_semi) g_semi = g_reg;
    io.FontDefault = g_reg;

    ApplyStyle();

    ImGui_ImplWin32_Init(hWnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_LogoSRV = LoadLogoTexture(g_pd3dDevice, &g_LogoW, &g_LogoH);
    g_bgDevice = g_pd3dDevice;

    const float clear_color[4] = { 18.0f / 255.0f, 18.0f / 255.0f, 20.0f / 255.0f, 1.0f };
    bool done = false;
    bool g_SwapChainOccluded = false;

    while (!done && s_Running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done || !s_Running) break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(10);
            continue;
        }

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            g_mainRenderTargetView->Release();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;

            ID3D11Texture2D* pBackBuffer2 = nullptr;
            g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer2));
            g_pd3dDevice->CreateRenderTargetView(pBackBuffer2, nullptr, &g_mainRenderTargetView);
            pBackBuffer2->Release();
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        g_sdkReady = GameServer::IsEngineReady();
        g_inMatch = (GameServer::State() == ServerState::Listening);

        if (g_tab == 0 && !SubVisible(g_sub))
            g_sub = SubServer;

        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);

        constexpr ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

        if (ImGui::Begin("Nihon##main", nullptr, flags)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const float W = ImGui::GetWindowSize().x;
            const float H = ImGui::GetWindowSize().y;

            DrawBackground(dl, wp, W, H);
            TopBar(dl, wp, W);

            ImGui::SetCursorPos(ImVec2(S(kPad), S(kBarH + 16.0f)));
            ImGui::BeginChild("##content", ImVec2(W - S(kPad) * 2.0f, H - S(kBarH + 16.0f + 18.0f)), 0,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            if (g_tab == 0) {
                const int picked = SubPills();
                if (picked >= 0)
                    Navigate(0, picked);
                ImGui::Dummy(ImVec2(0, S(4)));

                switch (g_sub) {
                case SubServer:   PageServer();   break;
                case SubArena:    PageArena();    break;
                case SubPlaylist: PagePlaylist(); break;
                case SubTeams:    PageTeams();    break;
                case SubConsole:  PageConsole();  break;
                case SubSettings: PageSettings(); break;
                }
            } else {
                PageDump();
            }
            ImGui::EndChild();

            if (ImGui::IsMouseClicked(0) && io.MousePos.y >= 0.0f && io.MousePos.y < S(kBarH) &&
                !ImGui::IsAnyItemHovered() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                ReleaseCapture();
                SendMessageW(g_Hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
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

    if (g_bgSRV) { g_bgSRV->Release(); g_bgSRV = nullptr; }
    if (g_LogoSRV) { g_LogoSRV->Release(); g_LogoSRV = nullptr; }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (g_mainRenderTargetView) g_mainRenderTargetView->Release();
    if (g_pSwapChain) g_pSwapChain->Release();
    if (g_pd3dDeviceContext) g_pd3dDeviceContext->Release();
    if (g_pd3dDevice) g_pd3dDevice->Release();

    DestroyWindow(hWnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    g_Hwnd = nullptr;
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}

}

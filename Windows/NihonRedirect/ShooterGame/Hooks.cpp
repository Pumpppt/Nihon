#include "../Engine/pch.h"
#include "Hooks.h"
#include "../Engine/Unreal.h"
#include "../FortniteGame/CurlFallback.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Logger.h"
#include "../Engine/Redirection.h"
#include "../Engine/Stage.h"
#include <iterator>
#include <cstdio>

namespace Nihon
{
namespace ShooterGame
{
namespace
{
const Patchfinder::StringNeedle ShooterProcessRequestNeedles[] = {
Patchfinder::Wide(L"STAT_FCurlHttpRequest_ProcessRequest"),
Patchfinder::Wide(L"%p: request (easy handle:%p) has been added to threaded queue for processing"),
Patchfinder::Wide(L"Could not set libcurl options for easy handle, processing HTTP request failed"),
Patchfinder::Narrow("STAT_FCurlHttpRequest_ProcessRequest"),
Patchfinder::Narrow("Could not set libcurl options for easy handle, processing HTTP request failed"),
};

HANDLE g_verified[2] = {nullptr, nullptr};
volatile LONG g_requestCount = 0;

using FnDelegateOp = void(__fastcall*)(void* delegatePtr);

static FnDelegateOp g_vgDelegateBroadcast = nullptr;
static FnDelegateOp g_vgDelegateDestroy   = nullptr;
static void*        g_vgInitializeOrig    = nullptr;

static bool WritePatchBytes(uint8_t* addr, const uint8_t* bytes, size_t count)
{
    DWORD oldProtect = 0;
    if (!VirtualProtect(addr, count, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    memcpy(addr, bytes, count);
    VirtualProtect(addr, count, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), addr, count);
    return true;
}

static bool PatchVtableSlot(uint64_t slot, void* hook, void** original, uint64_t expectedTarget)
{
    __try
    {
        DWORD oldProtect;
        if (!VirtualProtect((void*)slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
            return false;
        if (original)
            *original = (void*)expectedTarget;
        *(void**)slot = hook;
        VirtualProtect((void*)slot, sizeof(void*), oldProtect, &oldProtect);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static void __fastcall VanguardInitializeHook(void* self, void* onSuccess, void* onFailure)
{
    Logger::Info("shooter", "[VG-BYPASS] UVanguardManager::Initialize skipped (self=%p)", self);

    if (onSuccess && g_vgDelegateBroadcast)
        g_vgDelegateBroadcast(onSuccess);
    if (onSuccess && g_vgDelegateDestroy)
        g_vgDelegateDestroy(onSuccess);
    if (onFailure && g_vgDelegateDestroy)
        g_vgDelegateDestroy(onFailure);
}

static uint64_t FindEncryptedWideStringInRData(uint64_t gameBase, const wchar_t* target)
{
    auto rdata = PE::RData(gameBase);
    if (!rdata || rdata.size < 0x20)
        return 0;

    size_t targetLen = wcslen(target);
    if (targetLen < 2 || targetLen > 200)
        return 0;

    const uint8_t* base = rdata.begin;
    const uint8_t* end  = rdata.begin + rdata.size;

    for (size_t off = 0; off + 0x18 + (targetLen * 2) <= rdata.size; off += 4)
    {
        const uint8_t* blob = base + off;
        uint32_t charCount = *(const uint32_t*)(blob + 0x12);
        uint16_t encFlag   = *(const uint16_t*)(blob + 0x16);

        if (charCount != targetLen && charCount != targetLen + 1)
            continue;
        if (encFlag != 0 && encFlag != 1)
            continue;
        if (blob + 0x18 + charCount * 2 > end)
            continue;

        bool match = true;
        const uint8_t* enc = blob + 0x18;
        for (size_t i = 0; i < targetLen; ++i)
        {
            uint8_t lo = enc[i * 2];
            uint8_t hi = enc[i * 2 + 1];
            if (encFlag == 1)
            {
                lo ^= blob[(i * 2) % 18];
                hi ^= blob[(i * 2 + 1) % 18];
            }
            wchar_t ch = (wchar_t)(lo | ((uint16_t)hi << 8));
            if (ch != target[i])
            {
                match = false;
                break;
            }
        }
        if (match)
            return (uint64_t)blob;
    }
    return 0;
}

static uint64_t FindRipRefInText(uint64_t gameBase, uint64_t targetAddr)
{
    auto text = PE::Text(gameBase);
    if (!text || text.size < 8)
        return 0;

    const uint8_t* start = text.begin;
    const uint8_t* end   = text.begin + text.size;

    for (const uint8_t* dispPtr = start + 2; dispPtr + 4 <= end; ++dispPtr)
    {
        if ((dispPtr[-1] & 0xC7) != 0x05)
            continue;
        int32_t disp = *(const int32_t*)dispPtr;
        uint64_t resolved = (uint64_t)(dispPtr + 4) + disp;
        if (resolved == targetAddr)
            return (uint64_t)(dispPtr - 1);
    }
    return 0;
}

static bool ResolveDelegateTargets(uint64_t fnInit, uint64_t gameBase, FnDelegateOp& outBroadcast, FnDelegateOp& outDestroy)
{
    DWORD64 imgBase = 0;
    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry((DWORD64)fnInit, &imgBase, nullptr);
    uint64_t fnEnd = (rf && imgBase) ? (imgBase + rf->EndAddress) : (fnInit + 0x1000);
    if (fnEnd <= fnInit || fnEnd - fnInit > 0x4000)
        fnEnd = fnInit + 0x1000;

    auto text = PE::Text(gameBase);
    if (!text)
        return false;
    uint64_t textBegin = (uint64_t)text.begin;
    uint64_t textEnd   = textBegin + text.size;

    struct CallSite { uint64_t site; uint64_t target; };
    CallSite calls[256];
    int callCount = 0;

    const uint8_t* p   = (const uint8_t*)fnInit;
    const uint8_t* end = (const uint8_t*)fnEnd;
    for (; p + 5 <= end && callCount < 256; ++p)
    {
        if (p[0] != 0xE8)
            continue;
        int32_t disp = *(const int32_t*)(p + 1);
        uint64_t target = (uint64_t)(p + 5) + disp;
        if (target >= textBegin && target < textEnd)
            calls[callCount++] = { (uint64_t)p, target };
    }

    for (int i = 0; i + 2 < callCount; ++i)
    {
        if (calls[i].target != calls[i + 1].target &&
            calls[i + 1].target == calls[i + 2].target &&
            (calls[i + 1].site - calls[i].site) <= 24 &&
            (calls[i + 2].site - calls[i + 1].site) <= 24)
        {
            outBroadcast = (FnDelegateOp)calls[i].target;
            outDestroy   = (FnDelegateOp)calls[i + 1].target;
            return true;
        }
    }
    return false;
}

int PatchVanguardManager(uint64_t gameBase)
{
    Logger::Info("shooter", "[VG] === Vanguard dynamic bypass start ===");

    const wchar_t* needles[] = { L"vanguard.required", L"vanguard.accessurl", L"DRIVER_ERROR" };
    uint64_t fnInit = 0;

    for (const wchar_t* needle : needles)
    {
        uint64_t strAddr = FindEncryptedWideStringInRData(gameBase, needle);
        if (!strAddr)
            continue;

        uint64_t ref = FindRipRefInText(gameBase, strAddr);
        if (!ref)
            continue;

        fnInit = Patchfinder::FindFunctionStart(ref, gameBase);
        if (fnInit)
            break;
    }

    if (!fnInit)
    {
        Logger::Warn("shooter", "[VG-BYPASS] Failed to dynamically locate UVanguardManager::Initialize.");
        Logger::Info("shooter", "[VG] === Vanguard dynamic bypass complete (0 functions patched) ===");
        return 0;
    }

    FnDelegateOp broadcast = nullptr;
    FnDelegateOp destroy   = nullptr;
    if (!ResolveDelegateTargets(fnInit, gameBase, broadcast, destroy))
    {
        Logger::Warn("shooter", "[VG-BYPASS] Failed to resolve delegate broadcast/destructor targets from rva 0x%llx.",
                     (unsigned long long)(fnInit - gameBase));
        Logger::Info("shooter", "[VG] === Vanguard dynamic bypass complete (0 functions patched) ===");
        return 0;
    }

    uint64_t vtableSlot = Patchfinder::FindPointerInRData(fnInit, gameBase);
    if (!vtableSlot)
    {
        Logger::Warn("shooter", "[VG-BYPASS] Failed to locate UVanguardManager::Initialize vtable slot for rva 0x%llx.",
                     (unsigned long long)(fnInit - gameBase));
        Logger::Info("shooter", "[VG] === Vanguard dynamic bypass complete (0 functions patched) ===");
        return 0;
    }

    g_vgDelegateBroadcast = broadcast;
    g_vgDelegateDestroy   = destroy;

    if (!PatchVtableSlot(vtableSlot, (void*)&VanguardInitializeHook, &g_vgInitializeOrig, fnInit))
    {
        Logger::Warn("shooter", "[VG-BYPASS] Failed to patch UVanguardManager::Initialize vtable slot at rva 0x%llx.",
                     (unsigned long long)(vtableSlot - gameBase));
        Logger::Info("shooter", "[VG] === Vanguard dynamic bypass complete (0 functions patched) ===");
        return 0;
    }

    Logger::Info("shooter",
                 "[VG-BYPASS] Hooked UVanguardManager::Initialize (fn rva=0x%llx, slot rva=0x%llx, broadcast rva=0x%llx, dtor rva=0x%llx)",
                 (unsigned long long)(fnInit - gameBase),
                 (unsigned long long)(vtableSlot - gameBase),
                 (unsigned long long)((uint64_t)broadcast - gameBase),
                 (unsigned long long)((uint64_t)destroy - gameBase));
    Logger::Info("shooter", "[VG] === Vanguard dynamic bypass complete (1 functions patched) ===");
    return 1;
}

uint64_t FindProcessRequestRef(uint64_t module)
{
return Patchfinder::FindFirstStringRef(ShooterProcessRequestNeedles, std::size(ShooterProcessRequestNeedles), module);
}

bool ProcessRequestHook(Unreal::FCurlHttpRequest* self)
{
if (self)
{
if (InterlockedIncrement(&g_requestCount) == 1)
SetStage("shooter:first request");
self->RedirectRequest(false);
}
SetStage("shooter:processrequest original");
return Unreal::FCurlHttpRequest::ProcessRequestOG(self);
}

bool InstallVtableHook(uint64_t moduleBase)
{
uint64_t ref = FindProcessRequestRef(moduleBase);
if (!ref)
return false;
uint64_t processRequest = Patchfinder::FindFunctionStart(ref, moduleBase);
if (!processRequest)
return false;
auto text = PE::Text(moduleBase);
if (text && (processRequest < (uint64_t)text.begin || processRequest >= (uint64_t)text.begin + text.size))
return false;
uint64_t vft = Patchfinder::FindPointerInRData(processRequest, moduleBase);
if (!vft)
return false;
if (!PatchVtableSlot(vft, (void*)ProcessRequestHook, (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG, processRequest))
return false;
Logger::Info("shooter", "fcurlhttprequest::processrequest vtable hook installed (fn 0x%llx, slot 0x%llx)",
(unsigned long long)processRequest, (unsigned long long)vft);
return true;
}

DWORD WINAPI VerifyVtableThread(LPVOID)
{
if (WaitForSingleObject(g_verified[0], 30000) == WAIT_OBJECT_0)
CurlFallback::Uninstall(CurlFallback::ModuleGame);
return 0;
}

int PatchRiotApiBoringSslVerify(uint64_t riotBase)
{
auto text = PE::Text(riotBase);
if (!text || text.size < 64)
return 0;
const uint8_t* p = (const uint8_t*)text.begin;
size_t len = text.size;
int patched = 0;
const uint8_t x509Sig[] = {
0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x20, 0x4C,
0x89, 0x40, 0x18, 0x48, 0x89, 0x50, 0x10, 0x48,
0x89, 0x48, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54,
0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83,
0xEC, 0x50, 0x4D, 0x8B, 0xE0, 0x41, 0xC6, 0x00, 0x50
};
for (size_t i = 0; i + sizeof(x509Sig) < len; ++i)
{
if (p[i] == 0x48 && memcmp(p + i, x509Sig, sizeof(x509Sig)) == 0)
{
const uint8_t retTrue[] = { 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3 };
if (WritePatchBytes((uint8_t*)(p + i), retTrue, sizeof(retTrue)))
{
patched++;
Logger::Info("shooter", "patched riotapi x509 verify_cert_chain at rva 0x%llx",
(unsigned long long)((uint64_t)(p + i) - riotBase));
}
break;
}
}
const uint8_t curlVerifySig[] = {
0x0F, 0xB6, 0x83, 0x38, 0x03, 0x00, 0x00, 0x84,
0xC0, 0x74, 0x2E, 0x45, 0x84, 0xED, 0x0F, 0x84
};
for (size_t i = 0x80; i + sizeof(curlVerifySig) < len; ++i)
{
if (p[i] == 0x0F && memcmp(p + i, curlVerifySig, sizeof(curlVerifySig)) == 0)
{
const uint8_t jmpSkip[] = { 0xEB, 0x2E };
if (WritePatchBytes((uint8_t*)(p + i + 9), jmpSkip, sizeof(jmpSkip)))
{
patched++;
Logger::Info("shooter", "patched riotapi curl verify_result branch at rva 0x%llx",
(unsigned long long)((uint64_t)(p + i + 9) - riotBase));
}
for (size_t back = 0x50; back <= 0x80; ++back)
{
const uint8_t* callSite = p + i - back;
if (callSite[0] == 0xE8 && callSite[12] == 0x44 && callSite[13] == 0x8B && callSite[14] == 0xF8)
{
int32_t disp = *(const int32_t*)(callSite + 1);
uint64_t fnAddr = (uint64_t)(callSite + 5) + disp;
const uint8_t retZero[] = { 0x33, 0xC0, 0xC3 };
if (WritePatchBytes((uint8_t*)fnAddr, retZero, sizeof(retZero)))
{
patched++;
Logger::Info("shooter", "patched riotapi SSL_get_verify_result at rva 0x%llx",
(unsigned long long)(fnAddr - riotBase));
}
break;
}
}
break;
}
}
for (size_t i = 0x50; i + 24 < len; ++i)
{
if (p[i] == 0xC7 && p[i + 1] == 0x44 && p[i + 2] == 0x24 && p[i + 3] == 0x20 &&
p[i + 4] == 0xB4 && p[i + 5] == 0x01 && p[i + 6] == 0x00 && p[i + 7] == 0x00 &&
p[i + 8] == 0x4C && p[i + 9] == 0x8D && p[i + 10] == 0x0D &&
p[i + 15] == 0x33 && p[i + 16] == 0xD2 &&
p[i + 17] == 0x8D && p[i + 18] == 0x4A && p[i + 19] == 0x10 &&
p[i + 20] == 0x44 && p[i + 21] == 0x8D && p[i + 22] == 0x42 && p[i + 23] == 0x7D)
{
if (p[i - 11] == 0x8B && p[i - 10] == 0xD8 && p[i - 9] == 0x83 && p[i - 8] == 0xF8 && p[i - 7] == 0x01 &&
p[i - 6] == 0x0F && p[i - 5] == 0x85)
{
uint64_t fnStart = Patchfinder::FindFunctionStart((uint64_t)(p + i), riotBase);
if (fnStart)
{
const uint8_t retOk[] = { 0x33, 0xC0, 0xC3 };
if (WritePatchBytes((uint8_t*)fnStart, retOk, sizeof(retOk)))
{
patched++;
Logger::Info("shooter", "patched riotapi ssl_verify_peer_cert at rva 0x%llx",
(unsigned long long)(fnStart - riotBase));
}
}
}
else if (p[i - 7] == 0x8B && p[i - 6] == 0xD8 && p[i - 5] == 0x83 && p[i - 4] == 0xF8 && p[i - 3] == 0x01 &&
p[i - 2] == 0x75)
{
for (size_t back = 16; back <= 48; ++back)
{
if (p[i - back] == 0x38 && p[i - back + 1] == 0x98 && p[i - back + 2] == 0x28 &&
p[i - back + 3] == 0x01 && p[i - back + 4] == 0x00 && p[i - back + 5] == 0x00 &&
p[i - back + 6] == 0x74 && p[i - back + 7] == 0x4F)
{
const uint8_t jmpOk[] = { 0xEB, 0x4F };
if (WritePatchBytes((uint8_t*)(p + i - back + 6), jmpOk, sizeof(jmpOk)))
{
patched++;
Logger::Info("shooter", "patched riotapi inline ssl_verify_peer_cert at rva 0x%llx",
(unsigned long long)((uint64_t)(p + i - back + 6) - riotBase));
}
break;
}
}
}
}
}
return patched;
}

DWORD WINAPI WatchRiotApiThread(LPVOID)
{
for (int attempt = 0; attempt < 60; attempt++)
{
HMODULE riotApi = GetModuleHandleW(L"RiotGamesApi.dll");
if (riotApi)
{
PatchRiotApiBoringSslVerify((uint64_t)riotApi);
CurlFallback::HookModule((uint64_t)riotApi, CurlFallback::ModuleEos, "riotapi");
return 0;
}
Sleep(250);
}
return 0;
}
}

void NotifyRedirectVerified(bool isRiotApi)
{
int idx = isRiotApi ? 1 : 0;
if (g_verified[idx])
SetEvent(g_verified[idx]);
}

void Init()
{
SetStage("shooter:init");
Logger::Info("shooter", "valorant (ue4/ue5) redirect engine starting");
g_verified[0] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
g_verified[1] = CreateEventW(nullptr, TRUE, FALSE, nullptr);

uint64_t gameBase = (uint64_t)GetModuleHandleW(nullptr);

PatchVanguardManager(gameBase);

HMODULE riotApi = GetModuleHandleW(L"RiotGamesApi.dll");
int hookedGame = CurlFallback::HookModule(gameBase, CurlFallback::ModuleGame, "shootergame");
if (riotApi)
{
PatchRiotApiBoringSslVerify((uint64_t)riotApi);
CurlFallback::HookModule((uint64_t)riotApi, CurlFallback::ModuleEos, "riotapi");
}
else
CreateThread(nullptr, 0, WatchRiotApiThread, nullptr, 0, nullptr);

bool vtableHooked = InstallVtableHook(gameBase);
if (vtableHooked)
{
CreateThread(nullptr, 0, VerifyVtableThread, nullptr, 0, nullptr);
Logger::Info("shooter", "valorant redirect engine ready (vtable + curl fallback active)");
}
else if (hookedGame > 0)
{
Logger::Info("shooter", "valorant redirect engine ready (curl fallback active)");
}
else
{
Logger::Warn("shooter", "valorant redirect engine found no curl or vtable hooks");
}
SetStage("shooter:ready");
}
}
}
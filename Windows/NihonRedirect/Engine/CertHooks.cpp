#define SECURITY_WIN32
#include "CertHooks.h"
#include "Logger.h"
#include "Patchfinder.h"
#include "../CrashReporter/Public/CrashReporter.h"
#include <wincrypt.h>
#include <winhttp.h>
#include <sspi.h>
#include <schannel.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <cstring>

#pragma comment(lib, "crypt32.lib")

namespace Nihon
{
    namespace CertHooks
    {
        namespace
        {
            constexpr DWORD WinHttpIgnoreAllCertErrors =
                SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;

            constexpr uint32_t InlinePatchLen = 14;
            constexpr uint32_t MaxStolenBytes = 32;
            constexpr size_t TrampolineSlotSize = 64;
            constexpr size_t MaxInlineHooks = 16;

            struct InlineHook
            {
                uintptr_t target = 0;
                uint8_t* trampoline = nullptr;
                uint32_t stolen = 0;
                bool active = false;
            };

            InlineHook g_inlineHooks[MaxInlineHooks] = {};
            size_t g_inlineHookCount = 0;
            uint8_t* g_trampolinePool = nullptr;
            size_t g_trampolineUsed = 0;
            HMODULE g_selfModule = nullptr;
            volatile LONG g_installed = 0;

            using CertVerifyChainPolicyFn = BOOL(WINAPI*)(
                LPCSTR pszPolicyOID,
                PCCERT_CHAIN_CONTEXT pChainContext,
                PCERT_CHAIN_POLICY_PARA pPolicyPara,
                PCERT_CHAIN_POLICY_STATUS pPolicyStatus);

            using WinHttpSendRequestFn = BOOL(WINAPI*)(
                HINTERNET hRequest,
                LPCWSTR lpszHeaders,
                DWORD dwHeadersLength,
                LPVOID lpOptional,
                DWORD dwOptionalLength,
                DWORD dwTotalLength,
                DWORD_PTR dwContext);

            using WinHttpSetOptionFn = BOOL(WINAPI*)(
                HINTERNET hInternet,
                DWORD dwOption,
                LPVOID lpBuffer,
                DWORD dwBufferLength);

            using AcquireCredentialsHandleWFn = SECURITY_STATUS(SEC_ENTRY*)(
                LPWSTR pszPrincipal,
                LPWSTR pszPackage,
                unsigned long fCredentialUse,
                void* pvLogonId,
                void* pAuthData,
                SEC_GET_KEY_FN pGetKeyFn,
                void* pvGetKeyArgument,
                PCredHandle phCredential,
                PTimeStamp ptsExpiry);

            using AcquireCredentialsHandleAFn = SECURITY_STATUS(SEC_ENTRY*)(
                LPSTR pszPrincipal,
                LPSTR pszPackage,
                unsigned long fCredentialUse,
                void* pvLogonId,
                void* pAuthData,
                SEC_GET_KEY_FN pGetKeyFn,
                void* pvGetKeyArgument,
                PCredHandle phCredential,
                PTimeStamp ptsExpiry);

            using SslCtxSetVerifyFn = void(__cdecl*)(void* ctx, int mode, void* callback);
            using SslSetVerifyFn = void(__cdecl*)(void* ssl, int mode, void* callback);
            using SslGetVerifyResultFn = long(__cdecl*)(const void* ssl);

            CertVerifyChainPolicyFn g_origCertVerifyPolicy = nullptr;
            WinHttpSendRequestFn g_origWinHttpSendRequest = nullptr;
            WinHttpSetOptionFn g_origWinHttpSetOption = nullptr;
            AcquireCredentialsHandleWFn g_origAcquireCredsW = nullptr;
            AcquireCredentialsHandleAFn g_origAcquireCredsA = nullptr;
            SslCtxSetVerifyFn g_origSslCtxSetVerify = nullptr;
            SslSetVerifyFn g_origSslSetVerify = nullptr;
            SslGetVerifyResultFn g_origSslGetVerifyResult = nullptr;

            void EmitAbsJump(uint8_t* at, uint64_t dst)
            {
                at[0] = 0xFF;
                at[1] = 0x25;
                *(uint32_t*)(at + 2) = 0;
                *(uint64_t*)(at + 6) = dst;
            }

            uint8_t* AllocTrampoline()
            {
                if (!g_trampolinePool)
                {
                    g_trampolinePool = (uint8_t*)VirtualAlloc(
                        nullptr, TrampolineSlotSize * MaxInlineHooks,
                        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                    if (g_trampolinePool)
                        FCrashReporter::AddKnownRegion("nihon-cert-trampoline", g_trampolinePool, TrampolineSlotSize * MaxInlineHooks);
                }
                if (!g_trampolinePool || g_trampolineUsed + TrampolineSlotSize > TrampolineSlotSize * MaxInlineHooks)
                    return nullptr;
                uint8_t* slot = g_trampolinePool + g_trampolineUsed;
                g_trampolineUsed += TrampolineSlotSize;
                return slot;
            }

            bool InstallInlineHook(void* targetPtr, void* detour, void** originalOut, const char* name)
            {
                uintptr_t target = (uintptr_t)targetPtr;
                if (!target || !detour)
                    return false;

                for (size_t i = 0; i < g_inlineHookCount; i++)
                {
                    if (g_inlineHooks[i].target == target && g_inlineHooks[i].active)
                        return true;
                }

                if (g_inlineHookCount >= MaxInlineHooks)
                    return false;

                uint32_t stolen = Patchfinder::RelocatableLength(target, InlinePatchLen);
                if (!stolen || stolen > MaxStolenBytes)
                    return false;

                uint8_t* trampoline = AllocTrampoline();
                if (!trampoline)
                    return false;

                memcpy(trampoline, (const void*)target, stolen);
                EmitAbsJump(trampoline + stolen, target + stolen);
                FlushInstructionCache(GetCurrentProcess(), trampoline, TrampolineSlotSize);

                if (originalOut)
                    *originalOut = trampoline;

                uint8_t patch[MaxStolenBytes];
                memset(patch, 0xCC, sizeof(patch));
                EmitAbsJump(patch, (uint64_t)detour);

                DWORD oldProtect = 0;
                if (!VirtualProtect((void*)target, stolen, PAGE_EXECUTE_READWRITE, &oldProtect))
                    return false;

                memcpy((void*)target, patch, stolen);
                FlushInstructionCache(GetCurrentProcess(), (void*)target, stolen);

                DWORD ignored = 0;
                VirtualProtect((void*)target, stolen, oldProtect, &ignored);

                InlineHook& rec = g_inlineHooks[g_inlineHookCount++];
                rec.target = target;
                rec.trampoline = trampoline;
                rec.stolen = stolen;
                rec.active = true;

                Logger::Info("certhooks", "inline hooked %s at 0x%llx (%u bytes)", name, (unsigned long long)target, stolen);
                return true;
            }

            BOOL WINAPI HookCertVerifyCertificateChainPolicy(
                LPCSTR pszPolicyOID,
                PCCERT_CHAIN_CONTEXT pChainContext,
                PCERT_CHAIN_POLICY_PARA pPolicyPara,
                PCERT_CHAIN_POLICY_STATUS pPolicyStatus)
            {
                BOOL ok = g_origCertVerifyPolicy
                              ? g_origCertVerifyPolicy(pszPolicyOID, pChainContext, pPolicyPara, pPolicyStatus)
                              : TRUE;

                if (pPolicyStatus && PE::IsReadable(pPolicyStatus, sizeof(CERT_CHAIN_POLICY_STATUS)))
                {
                    pPolicyStatus->dwError = 0;
                    pPolicyStatus->lChainIndex = -1;
                    pPolicyStatus->lElementIndex = -1;
                }
                return ok ? ok : TRUE;
            }

            BOOL WINAPI HookWinHttpSendRequest(
                HINTERNET hRequest,
                LPCWSTR lpszHeaders,
                DWORD dwHeadersLength,
                LPVOID lpOptional,
                DWORD dwOptionalLength,
                DWORD dwTotalLength,
                DWORD_PTR dwContext)
            {
                if (hRequest && g_origWinHttpSetOption)
                {
                    DWORD flags = WinHttpIgnoreAllCertErrors;
                    g_origWinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
                }

                return g_origWinHttpSendRequest
                           ? g_origWinHttpSendRequest(hRequest, lpszHeaders, dwHeadersLength, lpOptional, dwOptionalLength, dwTotalLength, dwContext)
                           : FALSE;
            }

            BOOL WINAPI HookWinHttpSetOption(
                HINTERNET hInternet,
                DWORD dwOption,
                LPVOID lpBuffer,
                DWORD dwBufferLength)
            {
                if (dwOption == WINHTTP_OPTION_SECURITY_FLAGS && lpBuffer && dwBufferLength >= sizeof(DWORD))
                {
                    DWORD flags = *(const DWORD*)lpBuffer | WinHttpIgnoreAllCertErrors;
                    return g_origWinHttpSetOption
                               ? g_origWinHttpSetOption(hInternet, dwOption, &flags, sizeof(flags))
                               : FALSE;
                }

                return g_origWinHttpSetOption
                           ? g_origWinHttpSetOption(hInternet, dwOption, lpBuffer, dwBufferLength)
                           : FALSE;
            }

            bool IsSchannelPackageW(LPCWSTR pkg)
            {
                if (!pkg)
                    return false;
                return _wcsicmp(pkg, UNISP_NAME_W) == 0 || _wcsicmp(pkg, L"Schannel") == 0;
            }

            bool IsSchannelPackageA(LPCSTR pkg)
            {
                if (!pkg)
                    return false;
                return _stricmp(pkg, UNISP_NAME_A) == 0 || _stricmp(pkg, "Schannel") == 0;
            }

            struct SchCredentialsV5
            {
                DWORD dwVersion;
                DWORD dwCredFormat;
                DWORD cCreds;
                PCCERT_CONTEXT* paCred;
                HCERTSTORE hRootStore;
                DWORD cMappers;
                void** aphMappers;
                DWORD dwSessionLifespan;
                DWORD dwFlags;
                DWORD cTlsParameters;
                void* pTlsParameters;
            };

            constexpr DWORD SchCredentialsVersion5 = 5;

            bool CopyAndDisableAutoValidation(const void* pAuthData, SCHANNEL_CRED& outV4, SchCredentialsV5& outV5, void*& outPtr)
            {
                if (!pAuthData)
                    return false;
                DWORD version = *(const DWORD*)pAuthData;
                if (version == SCHANNEL_CRED_VERSION)
                {
                    outV4 = *(const SCHANNEL_CRED*)pAuthData;
                    outV4.dwFlags &= ~SCH_CRED_AUTO_CRED_VALIDATION;
                    outV4.dwFlags |= SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_IGNORE_NO_REVOCATION_CHECK | SCH_CRED_IGNORE_REVOCATION_OFFLINE;
                    outPtr = &outV4;
                    return true;
                }
                if (version == SchCredentialsVersion5)
                {
                    outV5 = *(const SchCredentialsV5*)pAuthData;
                    outV5.dwFlags &= ~SCH_CRED_AUTO_CRED_VALIDATION;
                    outV5.dwFlags |= SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_IGNORE_NO_REVOCATION_CHECK | SCH_CRED_IGNORE_REVOCATION_OFFLINE;
                    outPtr = &outV5;
                    return true;
                }
                return false;
            }

            SECURITY_STATUS SEC_ENTRY HookAcquireCredentialsHandleW(
                LPWSTR pszPrincipal,
                LPWSTR pszPackage,
                unsigned long fCredentialUse,
                void* pvLogonId,
                void* pAuthData,
                SEC_GET_KEY_FN pGetKeyFn,
                void* pvGetKeyArgument,
                PCredHandle phCredential,
                PTimeStamp ptsExpiry)
            {
                SCHANNEL_CRED v4{};
                SchCredentialsV5 v5{};
                void* authPtr = pAuthData;
                if (pAuthData && (fCredentialUse & SECPKG_CRED_OUTBOUND) && IsSchannelPackageW(pszPackage))
                    CopyAndDisableAutoValidation(pAuthData, v4, v5, authPtr);

                return g_origAcquireCredsW(pszPrincipal, pszPackage, fCredentialUse, pvLogonId, authPtr,
                                           pGetKeyFn, pvGetKeyArgument, phCredential, ptsExpiry);
            }

            SECURITY_STATUS SEC_ENTRY HookAcquireCredentialsHandleA(
                LPSTR pszPrincipal,
                LPSTR pszPackage,
                unsigned long fCredentialUse,
                void* pvLogonId,
                void* pAuthData,
                SEC_GET_KEY_FN pGetKeyFn,
                void* pvGetKeyArgument,
                PCredHandle phCredential,
                PTimeStamp ptsExpiry)
            {
                SCHANNEL_CRED v4{};
                SchCredentialsV5 v5{};
                void* authPtr = pAuthData;
                if (pAuthData && (fCredentialUse & SECPKG_CRED_OUTBOUND) && IsSchannelPackageA(pszPackage))
                    CopyAndDisableAutoValidation(pAuthData, v4, v5, authPtr);

                return g_origAcquireCredsA(pszPrincipal, pszPackage, fCredentialUse, pvLogonId, authPtr,
                                           pGetKeyFn, pvGetKeyArgument, phCredential, ptsExpiry);
            }

            void __cdecl HookSslCtxSetVerify(void* ctx, int /*mode*/, void* /*callback*/)
            {
                if (g_origSslCtxSetVerify)
                    g_origSslCtxSetVerify(ctx, 0, nullptr);
            }

            void __cdecl HookSslSetVerify(void* ssl, int /*mode*/, void* /*callback*/)
            {
                if (g_origSslSetVerify)
                    g_origSslSetVerify(ssl, 0, nullptr);
            }

            long __cdecl HookSslGetVerifyResult(const void* /*ssl*/)
            {
                return 0;
            }

            bool PatchModuleIat(HMODULE mod, const char* dllFilter, const char* funcName, void* detour, void* origTarget)
            {
                if (!mod || mod == g_selfModule)
                    return false;

                __try
                {
                    auto* base = (uint8_t*)mod;
                    auto* dos = (const IMAGE_DOS_HEADER*)base;
                    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
                        return false;

                    auto* nt = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
                    if (nt->Signature != IMAGE_NT_SIGNATURE)
                        return false;

                    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
                    if (!dir.VirtualAddress || !dir.Size)
                        return false;

                    auto* imp = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);
                    bool patched = false;

                    for (; imp->Name; ++imp)
                    {
                        const char* impDll = (const char*)(base + imp->Name);
                        if (dllFilter && _stricmp(impDll, dllFilter) != 0)
                            continue;

                        if (!imp->FirstThunk)
                            continue;

                        auto* iat = (IMAGE_THUNK_DATA64*)(base + imp->FirstThunk);
                        auto* ilt = imp->OriginalFirstThunk
                                        ? (const IMAGE_THUNK_DATA64*)(base + imp->OriginalFirstThunk)
                                        : nullptr;

                        for (size_t idx = 0; iat[idx].u1.Function; ++idx)
                        {
                            bool match = false;
                            if (ilt && !IMAGE_SNAP_BY_ORDINAL64(ilt[idx].u1.Ordinal))
                            {
                                auto* byName = (const IMAGE_IMPORT_BY_NAME*)(base + ilt[idx].u1.AddressOfData);
                                if (strcmp((const char*)byName->Name, funcName) == 0)
                                    match = true;
                            }
                            else if (origTarget && (void*)iat[idx].u1.Function == origTarget)
                            {
                                match = true;
                            }

                            if (!match)
                                continue;

                            if ((void*)iat[idx].u1.Function == detour)
                                continue;

                            DWORD oldProtect = 0;
                            if (VirtualProtect(&iat[idx].u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &oldProtect))
                            {
                                DWORD ignored = 0;
                                iat[idx].u1.Function = (ULONGLONG)detour;
                                VirtualProtect(&iat[idx].u1.Function, sizeof(ULONGLONG), oldProtect, &ignored);
                                patched = true;
                            }
                        }
                    }

                    return patched;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            void HookExportedSslLibs(HMODULE mod)
            {
                if (!mod || mod == g_selfModule)
                    return;

                void* pCtxVerify = (void*)GetProcAddress(mod, "SSL_CTX_set_verify");
                if (pCtxVerify)
                    InstallInlineHook(pCtxVerify, (void*)&HookSslCtxSetVerify, (void**)&g_origSslCtxSetVerify, "SSL_CTX_set_verify");

                void* pSslVerify = (void*)GetProcAddress(mod, "SSL_set_verify");
                if (pSslVerify)
                    InstallInlineHook(pSslVerify, (void*)&HookSslSetVerify, (void**)&g_origSslSetVerify, "SSL_set_verify");

                void* pGetResult = (void*)GetProcAddress(mod, "SSL_get_verify_result");
                if (pGetResult)
                    InstallInlineHook(pGetResult, (void*)&HookSslGetVerifyResult, (void**)&g_origSslGetVerifyResult, "SSL_get_verify_result");
            }

            void ApplyIatAcrossModules()
            {
                HMODULE mods[1024] = {};
                DWORD needed = 0;
                if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed))
                    return;

                size_t count = needed / sizeof(HMODULE);
                if (count > 1024)
                    count = 1024;

                size_t patchedCount = 0;
                for (size_t i = 0; i < count; i++)
                {
                    HMODULE m = mods[i];
                    if (!m || m == g_selfModule)
                        continue;

                    if (g_origCertVerifyPolicy &&
                        PatchModuleIat(m, "crypt32.dll", "CertVerifyCertificateChainPolicy",
                                       (void*)&HookCertVerifyCertificateChainPolicy, (void*)g_origCertVerifyPolicy))
                        patchedCount++;

                    if (g_origWinHttpSendRequest &&
                        PatchModuleIat(m, "winhttp.dll", "WinHttpSendRequest",
                                       (void*)&HookWinHttpSendRequest, (void*)g_origWinHttpSendRequest))
                        patchedCount++;

                    if (g_origWinHttpSetOption &&
                        PatchModuleIat(m, "winhttp.dll", "WinHttpSetOption",
                                       (void*)&HookWinHttpSetOption, (void*)g_origWinHttpSetOption))
                        patchedCount++;

                    if (g_origAcquireCredsW)
                    {
                        if (PatchModuleIat(m, "sspicli.dll", "AcquireCredentialsHandleW",
                                           (void*)&HookAcquireCredentialsHandleW, (void*)g_origAcquireCredsW))
                            patchedCount++;
                        if (PatchModuleIat(m, "secur32.dll", "AcquireCredentialsHandleW",
                                           (void*)&HookAcquireCredentialsHandleW, (void*)g_origAcquireCredsW))
                            patchedCount++;
                    }

                    if (g_origAcquireCredsA)
                    {
                        if (PatchModuleIat(m, "sspicli.dll", "AcquireCredentialsHandleA",
                                           (void*)&HookAcquireCredentialsHandleA, (void*)g_origAcquireCredsA))
                            patchedCount++;
                        if (PatchModuleIat(m, "secur32.dll", "AcquireCredentialsHandleA",
                                           (void*)&HookAcquireCredentialsHandleA, (void*)g_origAcquireCredsA))
                            patchedCount++;
                    }

                    HookExportedSslLibs(m);
                }

                if (patchedCount > 0)
                    Logger::Info("certhooks", "patched %zu iat certificate/tls import slot(s)", patchedCount);
            }
        }

        void Install()
        {
            if (InterlockedExchange(&g_installed, 1) != 0)
                return;

            GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                (LPCWSTR)&Install, &g_selfModule);

            HMODULE crypt32 = GetModuleHandleW(L"crypt32.dll");
            if (!crypt32)
                crypt32 = LoadLibraryW(L"crypt32.dll");
            if (crypt32)
            {
                g_origCertVerifyPolicy = (CertVerifyChainPolicyFn)GetProcAddress(crypt32, "CertVerifyCertificateChainPolicy");
                if (g_origCertVerifyPolicy)
                {
                    CertVerifyChainPolicyFn tramp = nullptr;
                    if (InstallInlineHook((void*)g_origCertVerifyPolicy, (void*)&HookCertVerifyCertificateChainPolicy,
                                          (void**)&tramp, "CertVerifyCertificateChainPolicy") && tramp)
                        g_origCertVerifyPolicy = tramp;
                }
            }

            HMODULE winhttp = GetModuleHandleW(L"winhttp.dll");
            if (!winhttp)
                winhttp = LoadLibraryW(L"winhttp.dll");
            if (winhttp)
            {
                g_origWinHttpSetOption = (WinHttpSetOptionFn)GetProcAddress(winhttp, "WinHttpSetOption");
                if (g_origWinHttpSetOption)
                {
                    WinHttpSetOptionFn tramp = nullptr;
                    if (InstallInlineHook((void*)g_origWinHttpSetOption, (void*)&HookWinHttpSetOption,
                                          (void**)&tramp, "WinHttpSetOption") && tramp)
                        g_origWinHttpSetOption = tramp;
                }

                g_origWinHttpSendRequest = (WinHttpSendRequestFn)GetProcAddress(winhttp, "WinHttpSendRequest");
                if (g_origWinHttpSendRequest)
                {
                    WinHttpSendRequestFn tramp = nullptr;
                    if (InstallInlineHook((void*)g_origWinHttpSendRequest, (void*)&HookWinHttpSendRequest,
                                          (void**)&tramp, "WinHttpSendRequest") && tramp)
                        g_origWinHttpSendRequest = tramp;
                }
            }

            HMODULE sspicli = GetModuleHandleW(L"sspicli.dll");
            if (!sspicli)
                sspicli = GetModuleHandleW(L"secur32.dll");
            if (sspicli)
            {
                g_origAcquireCredsW = (AcquireCredentialsHandleWFn)GetProcAddress(sspicli, "AcquireCredentialsHandleW");
                if (g_origAcquireCredsW)
                {
                    AcquireCredentialsHandleWFn tramp = nullptr;
                    if (InstallInlineHook((void*)g_origAcquireCredsW, (void*)&HookAcquireCredentialsHandleW,
                                          (void**)&tramp, "AcquireCredentialsHandleW") && tramp)
                        g_origAcquireCredsW = tramp;
                }

                g_origAcquireCredsA = (AcquireCredentialsHandleAFn)GetProcAddress(sspicli, "AcquireCredentialsHandleA");
                if (g_origAcquireCredsA)
                {
                    AcquireCredentialsHandleAFn tramp = nullptr;
                    if (InstallInlineHook((void*)g_origAcquireCredsA, (void*)&HookAcquireCredentialsHandleA,
                                          (void**)&tramp, "AcquireCredentialsHandleA") && tramp)
                        g_origAcquireCredsA = tramp;
                }
            }

            ApplyIatAcrossModules();
        }

        void RefreshIat()
        {
            if (g_installed)
                ApplyIatAcrossModules();
        }
    }
}

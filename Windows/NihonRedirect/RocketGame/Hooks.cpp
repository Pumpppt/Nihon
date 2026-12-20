#include "../Engine/pch.h"
#include "Hooks.h"
#include "../Engine/Unreal.h"
#include "../FortniteGame/CurlFallback.h"
#include "../Engine/Options.h"
#include "../Engine/Patchfinder.h"
#include "../Engine/Logger.h"
#include "../Engine/Redirection.h"
#include "../Engine/Dumper.h"
#include "../Engine/Stage.h"
#include <iterator>

namespace Nihon
{
    namespace RocketGame
    {
        namespace
        {
            // UE3 UHttpRequestCurl::ProcessRequest logs this when URL is empty (verified in RocketLeague.exe).
            const Patchfinder::StringNeedle RocketProcessRequestNeedles[] = {
                Patchfinder::Wide(L"Must set a URL before calling ProcessRequest."),
            };

            // UE3 FWebSocket::Shutdown (vtable slot +0 -> FWebSocket::Connect is at slot +3) and
            // FWebSocket::FWebSocket (called by FSocketSubsystem::CreateWebSocket, where params[0] is bUseSSL).
            const Patchfinder::StringNeedle WebSocketShutdownNeedles[] = {
                Patchfinder::Wide(L"FWebSocket::Shutdown this=%p WebSocketState=%d"),
            };

            const Patchfinder::StringNeedle WebSocketCtorNeedles[] = {
                Patchfinder::Wide(L"FWebSocket::FWebSocket this=%p Socket=%p"),
            };

            constexpr int WebSocketConnectRelativeSlot = 3;

            // EOSSDK-Win64-Shipping.dll uses UE4-style FCurlHttpRequest when symbols/strings are present.
            const Patchfinder::StringNeedle EosProcessRequestNeedles[] = {
                Patchfinder::Wide(L"STAT_FCurlHttpRequest_ProcessRequest"),
                Patchfinder::Wide(L"%p: request (easy handle:%p) has been added to threaded queue for processing"),
                Patchfinder::Narrow("STAT_FCurlHttpRequest_ProcessRequest"),
            };

            // Verified in RocketLeague.exe (UE3 x64):
            //   UHttpRequestCurl::ProcessRequest -> vtable slot +0
            //   UHttpRequestCurl::SetURL         -> vtable slot -4  (adds 0x98 to `this`, calls FString::operator=)
            //   UHttpRequestCurl::GetURL         -> vtable slot -8  (reads FString at `this + 0x98`)
            constexpr int DefaultSetUrlRelativeSlot = -4;
            constexpr uint32_t DefaultUrlOffset = 0x98;

            constexpr LONG MaxFaults = 5;
            constexpr LONG MaxVerifiedChecks = 3;
            constexpr size_t MaxUrlChars = 16384;

            using ProcessRequestFn = bool (*)(void* self);
            using SetUrlFn = void* (*)(void* self, Unreal::FString* url);
            using CreateWebSocketFn = void* (*)(void* self, Unreal::FString* desc, void* params);
            using WebSocketConnectFn = bool (*)(void* self, Unreal::FString* url);

            ProcessRequestFn g_processRequestOG = nullptr;
            SetUrlFn g_setUrl = nullptr;
            uint32_t g_urlOffset = DefaultUrlOffset;

            CreateWebSocketFn g_createWebSocketOG = nullptr;
            WebSocketConnectFn g_wsConnectOG = nullptr;

            volatile LONG g_faults = 0;
            volatile LONG g_disabled = 0;
            volatile LONG g_verified = 0;
            bool g_curlInstalled = false;

            HANDLE g_verifiedEvents[2] = {nullptr, nullptr};

            wchar_t* HeapWide(size_t chars)
            {
                return (wchar_t*)HeapAlloc(GetProcessHeap(), 0, chars * sizeof(wchar_t));
            }

            uint64_t FindRocketProcessRequestRef(uint64_t module)
            {
                return Patchfinder::FindFirstStringRef(RocketProcessRequestNeedles, std::size(RocketProcessRequestNeedles), module);
            }

            uint64_t FindEosProcessRequestRef(uint64_t module)
            {
                return Patchfinder::FindFirstStringRef(EosProcessRequestNeedles, std::size(EosProcessRequestNeedles), module);
            }

            bool PatchVtableSlot(uint64_t slot, void* hook, void** original, uint64_t processRequest)
            {
                __try
                {
                    DWORD oldProtect;
                    if (!VirtualProtect((void*)slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
                        return false;

                    if (original)
                        *original = (void*)processRequest;
                    *(void**)slot = hook;

                    VirtualProtect((void*)slot, sizeof(void*), oldProtect, &oldProtect);
                    return true;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            // Resolves UHttpRequestCurl::SetURL from the vtable around ProcessRequest's slot.
            bool ResolveSetUrl(uint64_t processRequestVft)
            {
                auto** vft = (void**)processRequestVft;

                // 1. Check the known slot (-4) with the known URL member offset (0x98) first.
                if (PE::IsReadable(&vft[DefaultSetUrlRelativeSlot], sizeof(void*)))
                {
                    uint64_t candidate = (uint64_t)vft[DefaultSetUrlRelativeSlot];
                    if (PE::IsExecutable(candidate) && Patchfinder::AddsOffsetToThis(candidate, DefaultUrlOffset))
                    {
                        g_setUrl = (SetUrlFn)candidate;
                        g_urlOffset = DefaultUrlOffset;
                        Logger::Info("rocket", "uhttprequestcurl seturl resolved at vtable[%d] (0x%llx, url offset 0x%x)",
                                     DefaultSetUrlRelativeSlot, (unsigned long long)candidate, g_urlOffset);
                        return true;
                    }
                }

                // 2. Scan nearby slots [-16..-1] in case a game update shifted the vtable slightly.
                for (int rel = -1; rel >= -16; rel--)
                {
                    if (!PE::IsReadable(&vft[rel], sizeof(void*)))
                        continue;

                    uint64_t candidate = (uint64_t)vft[rel];
                    if (PE::IsExecutable(candidate) && Patchfinder::AddsOffsetToThis(candidate, DefaultUrlOffset))
                    {
                        g_setUrl = (SetUrlFn)candidate;
                        g_urlOffset = DefaultUrlOffset;
                        Logger::Info("rocket", "uhttprequestcurl seturl resolved by scan at vtable[%d] (0x%llx, url offset 0x%x)",
                                     rel, (unsigned long long)candidate, g_urlOffset);
                        return true;
                    }
                }

                // 3. Fallback to the known slot if executable; runtime verification will confirm it works.
                if (PE::IsReadable(&vft[DefaultSetUrlRelativeSlot], sizeof(void*)))
                {
                    uint64_t candidate = (uint64_t)vft[DefaultSetUrlRelativeSlot];
                    if (PE::IsExecutable(candidate))
                    {
                        g_setUrl = (SetUrlFn)candidate;
                        g_urlOffset = DefaultUrlOffset;
                        Logger::Warn("rocket", "uhttprequestcurl seturl offset check missed, assuming vtable[%d] (0x%llx)",
                                     DefaultSetUrlRelativeSlot, (unsigned long long)candidate);
                        return true;
                    }
                }

                return false;
            }

            LONG OnFault(EXCEPTION_POINTERS* info)
            {
                LONG faults = InterlockedIncrement(&g_faults);
                auto record = info->ExceptionRecord;

                HMODULE module = nullptr;
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)record->ExceptionAddress, &module);

                Logger::Error("rocket", "redirect fault %ld/%ld in '%s': code 0x%08lx at 0x%llx (module 0x%llx+0x%llx)",
                              faults, MaxFaults, Stage, record->ExceptionCode,
                              (unsigned long long)record->ExceptionAddress, (unsigned long long)module,
                              (unsigned long long)((uint64_t)record->ExceptionAddress - (uint64_t)module));

                if (faults >= MaxFaults && InterlockedExchange(&g_disabled, 1) == 0)
                    Logger::Error("rocket", "vtable redirect disabled after repeated faults");

                return EXCEPTION_EXECUTE_HANDLER;
            }

            void RedirectRocketRequestImpl(void* self)
            {
                if (g_disabled || !g_setUrl)
                    return;

                SetStage("rocket:geturl");
                auto* urlField = (const Unreal::FString*)((const uint8_t*)self + g_urlOffset);
                if (!PE::IsReadable(urlField, sizeof(Unreal::FString)))
                    return;

                const wchar_t* raw = urlField->String;
                const uint32_t rawLen = urlField->Length;
                if (!raw || rawLen < 2 || rawLen > MaxUrlChars || !PE::IsReadable(raw, rawLen * sizeof(wchar_t)))
                    return;

                // Length includes the null terminator in UE3 FString.
                size_t charCount = rawLen - 1;
                while (charCount > 0 && raw[charCount - 1] == L'\0')
                    charCount--;
                if (charCount == 0)
                    return;

                Redirection::UrlView parts;
                if (!Redirection::SplitUrl(std::wstring_view(raw, charCount), parts) ||
                    !Redirection::ShouldRedirect(parts.host, parts.path))
                {
                    Logger::UrlFound(L"rocket", raw, false, nullptr);
                    return;
                }

                const std::wstring& base = Redirection::BackendBase();
                const bool needsSlash = parts.tail.empty() || parts.tail[0] != L'/';
                const size_t length = base.size() + (needsSlash ? 1 : 0) + parts.tail.size();

                wchar_t* buffer = length && length < MaxUrlChars ? HeapWide(length + 1) : nullptr;
                if (!buffer)
                    return;

                wmemcpy(buffer, base.data(), base.size());
                size_t cursor = base.size();
                if (needsSlash)
                    buffer[cursor++] = L'/';
                wmemcpy(buffer + cursor, parts.tail.data(), parts.tail.size());
                buffer[length] = 0;

                Unreal::FString rebuilt;
                rebuilt.String = buffer;
                rebuilt.Length = rebuilt.MaxSize = (uint32_t)length + 1;

                Logger::UrlFound(L"rocket", raw, true, buffer);

                SetStage("rocket:seturl");
                g_setUrl(self, &rebuilt);

                if (g_verified < MaxVerifiedChecks)
                {
                    SetStage("rocket:verify");
                    bool matches = urlField->String && urlField->Length > base.size() &&
                                   PE::IsReadable(urlField->String, base.size() * sizeof(wchar_t)) &&
                                   _wcsnicmp(urlField->String, base.c_str(), base.size()) == 0;
                    if (matches)
                    {
                        if (InterlockedIncrement(&g_verified) == 1)
                        {
                            Logger::Info("rocket", "uhttprequestcurl redirect verified");
                            NotifyRedirectVerified(false);
                        }
                    }
                    else
                    {
                        Logger::Warn("rocket", "uhttprequestcurl seturl did not update url field, disabling vtable redirect");
                        InterlockedExchange(&g_disabled, 1);
                    }
                }

                HeapFree(GetProcessHeap(), 0, buffer);
                SetStage("rocket:done");
            }

            bool ProcessRequestHook(void* self)
            {
                if (self)
                {
                    __try
                    {
                        RedirectRocketRequestImpl(self);
                    }
                    __except (OnFault(GetExceptionInformation()))
                    {
                    }
                }

                SetStage("rocket:processrequest original");
                return g_processRequestOG(self);
            }

            bool ProcessRequestHookEos(Unreal::FCurlHttpRequest* self)
            {
                if (self)
                    self->RedirectRequest(true);

                SetStage("rocket:processrequest original eos");
                return Unreal::FCurlHttpRequest::ProcessRequestOG__EOS(self);
            }

            // ---- WebSocket hooks (FWebSocket::Connect + FSocketSubsystem::CreateWebSocket) ----------------
            bool BackendUsesTls()
            {
                const std::wstring& base = Redirection::BackendBase();
                return _wcsnicmp(base.c_str(), L"https://", 8) == 0 || _wcsnicmp(base.c_str(), L"wss://", 6) == 0;
            }

            void* CreateWebSocketHook(void* self, Unreal::FString* desc, void* params)
            {
                // Params layout (verified in RocketLeague.exe FSocketSubsystem::CreateWebSocket):
                //   +0x00 uint32_t bUseSSL (0 = plain FSocket, non-zero = OpenSSL FSecureSocket + cert check)
                if (params && !BackendUsesTls())
                {
                    __try
                    {
                        SetStage("rocket-ws:create");
                        auto* useSsl = (uint32_t*)params;
                        if (PE::IsReadable(useSsl, sizeof(uint32_t)) && *useSsl != 0)
                        {
                            *useSsl = 0;
                            Logger::Info("rocket-ws", "downgraded websocket ssl -> plain socket (no cert required)");
                        }
                    }
                    __except (EXCEPTION_EXECUTE_HANDLER)
                    {
                    }
                }

                SetStage("rocket-ws:create original");
                return g_createWebSocketOG(self, desc, params);
            }

            bool RedirectWebSocketUrl(Unreal::FString* url, wchar_t*& outBuffer, Unreal::FString& outRebuilt)
            {
                outBuffer = nullptr;
                if (!url || !PE::IsReadable(url, sizeof(Unreal::FString)))
                    return false;

                const wchar_t* raw = url->String;
                const uint32_t rawLen = url->Length;
                if (!raw || rawLen < 2 || rawLen > MaxUrlChars || !PE::IsReadable(raw, rawLen * sizeof(wchar_t)))
                    return false;

                size_t charCount = rawLen - 1;
                while (charCount > 0 && raw[charCount - 1] == L'\0')
                    charCount--;
                if (charCount == 0)
                    return false;

                Redirection::UrlView parts;
                if (!Redirection::SplitUrl(std::wstring_view(raw, charCount), parts) ||
                    !Redirection::ShouldRedirect(parts.host, parts.path))
                {
                    Logger::UrlFound(L"rocket-ws", raw, false, nullptr);
                    return false;
                }

                // Swap scheme to ws:// (or wss:// if backend is https://) while keeping the backend authority.
                const std::wstring& base = Redirection::BackendBase();
                size_t schemeEnd = base.find(L"://");
                std::wstring_view authority = schemeEnd == std::wstring::npos
                                                  ? std::wstring_view(base)
                                                  : std::wstring_view(base).substr(schemeEnd + 3);
                const wchar_t* wsScheme = BackendUsesTls() ? L"wss://" : L"ws://";
                const size_t schemeLen = BackendUsesTls() ? 6 : 5;

                const bool needsSlash = parts.tail.empty() || parts.tail[0] != L'/';
                const size_t length = schemeLen + authority.size() + (needsSlash ? 1 : 0) + parts.tail.size();
                if (length == 0 || length >= MaxUrlChars)
                    return false;

                wchar_t* buffer = HeapWide(length + 1);
                if (!buffer)
                    return false;

                size_t cursor = 0;
                wmemcpy(buffer + cursor, wsScheme, schemeLen);
                cursor += schemeLen;
                wmemcpy(buffer + cursor, authority.data(), authority.size());
                cursor += authority.size();
                if (needsSlash)
                    buffer[cursor++] = L'/';
                wmemcpy(buffer + cursor, parts.tail.data(), parts.tail.size());
                buffer[length] = 0;

                outBuffer = buffer;
                outRebuilt.String = buffer;
                outRebuilt.Length = outRebuilt.MaxSize = (uint32_t)length + 1;

                Logger::UrlFound(L"rocket-ws", raw, true, buffer);
                return true;
            }

            bool WebSocketConnectHook(void* self, Unreal::FString* url)
            {
                wchar_t* buffer = nullptr;
                Unreal::FString rebuilt;
                bool redirected = false;

                if (self && url)
                {
                    __try
                    {
                        SetStage("rocket-ws:connect");
                        redirected = RedirectWebSocketUrl(url, buffer, rebuilt);
                    }
                    __except (EXCEPTION_EXECUTE_HANDLER)
                    {
                        redirected = false;
                    }
                }

                SetStage("rocket-ws:connect original");
                bool result = g_wsConnectOG(self, redirected ? &rebuilt : url);

                if (buffer)
                    HeapFree(GetProcessHeap(), 0, buffer);

                return result;
            }

            bool InitializeWebSocketHooks(uint64_t module)
            {
                SetStage("rocket-ws:init");
                bool connectHooked = false;
                bool createHooked = false;

                // 1. FWebSocket::Connect via FWebSocket::Shutdown vtable + 3
                uint64_t shutdownRef = Patchfinder::FindFirstStringRef(WebSocketShutdownNeedles,
                                                                       std::size(WebSocketShutdownNeedles), module);
                if (shutdownRef)
                {
                    uint64_t shutdownFn = Patchfinder::FindFunctionStart(shutdownRef, module);
                    uint64_t shutdownVft = shutdownFn ? Patchfinder::FindPointerInRData(shutdownFn, module) : 0;
                    if (shutdownVft)
                    {
                        uint64_t connectSlot = shutdownVft + (uint64_t)(WebSocketConnectRelativeSlot * (int)sizeof(void*));
                        if (PE::IsReadable((void*)connectSlot, sizeof(void*)))
                        {
                            uint64_t connectFn = *(uint64_t*)connectSlot;
                            if (PE::IsExecutable(connectFn) &&
                                PatchVtableSlot(connectSlot, (void*)WebSocketConnectHook, (void**)&g_wsConnectOG, connectFn))
                            {
                                Logger::Info("rocket-ws", "fwebsocket::connect vtable hook installed (slot 0x%llx, fn 0x%llx)",
                                             (unsigned long long)connectSlot, (unsigned long long)connectFn);
                                connectHooked = true;
                            }
                        }
                    }
                }

                if (!connectHooked)
                    Logger::Warn("rocket-ws", "fwebsocket::connect vtable hook not installed");

                // 2. FSocketSubsystem::CreateWebSocket via FWebSocket::FWebSocket caller -> vtable
                uint64_t ctorRef = Patchfinder::FindFirstStringRef(WebSocketCtorNeedles,
                                                                   std::size(WebSocketCtorNeedles), module);
                if (ctorRef)
                {
                    uint64_t ctorFn = Patchfinder::FindFunctionStart(ctorRef, module);
                    if (ctorFn)
                    {
                        uint64_t calls[8] = {};
                        size_t callCount = Patchfinder::FindCallSites(ctorFn, module, calls, std::size(calls));
                        for (size_t i = 0; i < callCount && !createHooked; i++)
                        {
                            uint64_t callerFn = Patchfinder::FindFunctionStart(calls[i], module);
                            if (!callerFn)
                                continue;

                            uint64_t createSlot = Patchfinder::FindPointerInRData(callerFn, module);
                            if (createSlot &&
                                PatchVtableSlot(createSlot, (void*)CreateWebSocketHook, (void**)&g_createWebSocketOG, callerFn))
                            {
                                Logger::Info("rocket-ws", "createwebsocket vtable hook installed (slot 0x%llx, fn 0x%llx)",
                                             (unsigned long long)createSlot, (unsigned long long)callerFn);
                                createHooked = true;
                            }
                        }
                    }
                }

                if (!createHooked)
                    Logger::Warn("rocket-ws", "createwebsocket vtable hook not installed (ssl downgrade unavailable)");

                return connectHooked || createHooked;
            }

            bool InitializeRocketVtable(uint64_t module, uint64_t knownRef)
            {
                SetStage("rocket:find processrequest");
                uint64_t ref = knownRef ? knownRef : FindRocketProcessRequestRef(module);
                if (!ref)
                    return false;

                uint64_t processRequest = Patchfinder::FindFunctionStart(ref, module);
                if (!processRequest)
                {
                    Logger::Warn("rocket", "failed to locate uhttprequestcurl::processrequest prologue");
                    return false;
                }

                Logger::Info("rocket", "uhttprequestcurl::processrequest at 0x%llx (pdata)", (unsigned long long)processRequest);

                auto text = PE::Text(module);
                if (text && (processRequest < (uint64_t)text.begin || processRequest >= (uint64_t)text.begin + text.size))
                {
                    Logger::Warn("rocket", "processrequest outside text section, false positive");
                    return false;
                }

                uint64_t processRequestVft = Patchfinder::FindPointerInRData(processRequest, module);
                if (!processRequestVft)
                {
                    Logger::Warn("rocket", "vtable entry not found for uhttprequestcurl::processrequest");
                    return false;
                }

                if (!ResolveSetUrl(processRequestVft))
                {
                    Logger::Warn("rocket", "failed to resolve uhttprequestcurl::seturl, keeping curl fallback");
                    return false;
                }

                if (!PatchVtableSlot(processRequestVft, (void*)ProcessRequestHook, (void**)&g_processRequestOG, processRequest))
                {
                    Logger::Error("rocket", "exception patching uhttprequestcurl vtable");
                    return false;
                }

                Logger::Info("rocket", "uhttprequestcurl::processrequest vtable hook installed (slot 0x%llx)",
                             (unsigned long long)processRequestVft);
                return true;
            }

            bool InitializeEosVtable(uint64_t eosModule)
            {
                uint64_t ref = FindEosProcessRequestRef(eosModule);
                if (!ref)
                    return false;

                uint64_t processRequest = Patchfinder::FindFunctionStart(ref, eosModule);
                if (!processRequest)
                    return false;

                uint64_t vft = Patchfinder::FindPointerInRData(processRequest, eosModule);
                if (!vft)
                    return false;

                if (!PatchVtableSlot(vft, (void*)ProcessRequestHookEos,
                                     (void**)&Unreal::FCurlHttpRequest::ProcessRequestOG__EOS, processRequest))
                    return false;

                Logger::Info("rocket", "eossdk processrequest vtable hook installed (slot 0x%llx)", (unsigned long long)vft);
                return true;
            }
        }

        void NotifyRedirectVerified(bool isEos)
        {
            HANDLE event = g_verifiedEvents[isEos ? 1 : 0];
            if (event)
                SetEvent(event);

            // Once the vtable hook is verified on a live request, its curl stop-gap is no longer needed.
            if (g_curlInstalled)
                CurlFallback::Uninstall(isEos ? CurlFallback::ModuleEos : CurlFallback::ModuleGame);
        }

        void Init()
        {
            SetStage("rocket:init");

            Unreal::backend.String = Options::BackendUrl.data();
            Unreal::backend.Length = (uint32_t)Options::BackendUrl.size() + 1;
            Unreal::backend.MaxSize = (uint32_t)Options::BackendUrl.size() + 1;

            Redirection::Prepare();

            g_verifiedEvents[0] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_verifiedEvents[1] = CreateEventW(nullptr, TRUE, FALSE, nullptr);

            Logger::Info("rocket", "rocket league redirect engine starting");

            const uint64_t gameModule = PE::ImageBase;
            if (!gameModule)
            {
                Logger::Error("rocket", "main module base unknown, nothing to hook");
                return;
            }

            HMODULE eosModule = GetModuleHandleA("EOSSDK-Win64-Shipping");
            if (!eosModule)
                eosModule = LoadLibraryA("EOSSDK-Win64-Shipping");

            if (Options::Mode == RedirectMode::Dumper)
            {
                Dumper::Init("rocketleague");
                SetStage("rocket:dumper curl");
                if (CurlFallback::Install(gameModule, eosModule))
                    Logger::Info("rocket", "rocket league dumper mode ready (no redirection, capturing requests and responses)");
                else
                    Logger::Error("rocket", "rocket league dumper mode failed to hook curl_easy_setopt");
                SetStage("rocket:ready");
                return;
            }

            // 1. curl_easy_setopt first: covers both RocketLeague.exe (libcurl 7.67.0) and EOSSDK-Win64-Shipping.dll
            //    immediately so nothing leaves unredirected while the vtable hook is being resolved.
            SetStage("rocket:curl fallback");
            g_curlInstalled = CurlFallback::Install(gameModule, eosModule);

            // 2. Hook UE3 UHttpRequestCurl::ProcessRequest vtable slot.
            bool gameHooked = false;
            const ULONGLONG deadline = GetTickCount64() + 4000;
            for (;;)
            {
                uint64_t ref = FindRocketProcessRequestRef(gameModule);
                if (ref)
                {
                    gameHooked = InitializeRocketVtable(gameModule, ref);
                    break;
                }

                if (GetTickCount64() >= deadline)
                    break;
                Sleep(20);
            }

            bool eosHooked = false;
            if (eosModule)
                eosHooked = InitializeEosVtable((uint64_t)eosModule);

            if (eosHooked && g_curlInstalled)
                CurlFallback::Uninstall(CurlFallback::ModuleEos);

            // 3. Hook UE3 WebSocket creation (disable SSL for plain local backends) and Connect (redirect ws/wss URLs).
            bool wsHooked = InitializeWebSocketHooks(gameModule);

            if (gameHooked)
            {
                Logger::Info("rocket", "rocket league redirect engine ready (vtable hooked%s%s)",
                             wsHooked ? ", ws hooked" : "",
                             g_curlInstalled ? ", curl fallback armed until first verified request" : "");
            }
            else if (g_curlInstalled)
            {
                Logger::Info("rocket", "rocket league redirect engine ready, curl fallback active");
            }
            else
            {
                Logger::Error("rocket", "all redirect strategies failed, no redirect active");
            }

            SetStage("rocket:ready");
        }
    }
}

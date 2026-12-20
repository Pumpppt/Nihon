#include "../../Engine/pch.h"
#include "UEFN.h"
#include "../CurlFallback.h"
#include "../../Engine/Options.h"
#include "../../Engine/Logger.h"
#include "../../Engine/Patchfinder.h"
#include "../../Engine/Stage.h"
#include <psapi.h>
#include <cctype>
#pragma comment(lib, "psapi.lib")
#include <shlobj.h>
#include <string>
#include <vector>

namespace Nihon
{
    namespace UEFN
    {
        namespace
        {
            bool g_memLeakFixed = false;

            uintptr_t SigScan(HMODULE module, const char* signature)
            {
                if (!module)
                    return 0;

                MODULEINFO info{};
                if (!GetModuleInformation(GetCurrentProcess(), module, &info, sizeof(info)))
                    return 0;

                Patchfinder::Pattern pattern(signature);
                return (uintptr_t)pattern.Scan((const uint8_t*)info.lpBaseOfDll, info.SizeOfImage);
            }

            void SetIniKey(const std::wstring& filePath, const wchar_t* section, const wchar_t* key, const wchar_t* value)
            {
                if (filePath.empty())
                    return;

                size_t slashPos = filePath.find_last_of(L"\\/");
                if (slashPos != std::wstring::npos)
                    CreateDirectoryW(filePath.substr(0, slashPos).c_str(), nullptr);

                WritePrivateProfileStringW(section, key, value, filePath.c_str());
            }

            void AutoEnableCurlInIniFiles()
            {
                wchar_t localAppData[MAX_PATH] = {};
                if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData)))
                {
                    std::wstring configDir = std::wstring(localAppData) + L"\\UnrealEditorFortnite\\Saved\\Config";
                    SetIniKey(configDir + L"\\WindowsEditor\\Engine.ini", L"HTTP", L"bEnableCURLInEditor", L"True");
                    SetIniKey(configDir + L"\\WindowsEditor\\Engine.ini", L"HTTP.Curl", L"bEnableCURLInEditor", L"True");
                    SetIniKey(configDir + L"\\Windows\\Engine.ini", L"HTTP", L"bEnableCURLInEditor", L"True");
                    SetIniKey(configDir + L"\\Windows\\Engine.ini", L"HTTP.Curl", L"bEnableCURLInEditor", L"True");
                }

                wchar_t currentDir[MAX_PATH] = {};
                GetCurrentDirectoryW(MAX_PATH, currentDir);
                std::wstring localEngineIni = std::wstring(currentDir) + L"\\Config\\DefaultEngine.ini";
                SetIniKey(localEngineIni, L"HTTP", L"bEnableCURLInEditor", L"True");
                SetIniKey(localEngineIni, L"HTTP.Curl", L"bEnableCURLInEditor", L"True");

                LPWSTR cmdLine = GetCommandLineW();
                if (cmdLine)
                {
                    std::wstring cmd(cmdLine);
                    size_t projPos = cmd.find(L".uproject");
                    if (projPos != std::wstring::npos)
                    {
                        size_t startQuote = cmd.rfind(L"\"", projPos);
                        size_t startSpace = cmd.rfind(L" ", projPos);
                        size_t start = startQuote != std::wstring::npos ? startQuote + 1
                                                                         : (startSpace != std::wstring::npos ? startSpace + 1 : 0);
                        std::wstring uprojectPath = cmd.substr(start, projPos + 9 - start);
                        size_t lastSlash = uprojectPath.find_last_of(L"\\/");
                        if (lastSlash != std::wstring::npos)
                        {
                            std::wstring projDir = uprojectPath.substr(0, lastSlash);
                            std::wstring projEngineIni = projDir + L"\\Config\\DefaultEngine.ini";
                            SetIniKey(projEngineIni, L"HTTP", L"bEnableCURLInEditor", L"True");
                            SetIniKey(projEngineIni, L"HTTP.Curl", L"bEnableCURLInEditor", L"True");
                        }
                    }
                }

                Logger::Info("uefn", "auto configured benablecurlineditor in project and editor ini files");
            }

            void ApplyMemoryFixes()
            {
                if (!Options::FixMemLeakUefn || g_memLeakFixed)
                    return;

                HMODULE engine = GetModuleHandleA("UnrealEditorFortnite-Engine-Win64-Shipping.dll");
                if (!engine) engine = GetModuleHandleA("UnrealEditorFortnite-Win64-Shipping.exe");
                if (!engine) engine = GetModuleHandleA(nullptr);
                if (!engine)
                    return;

                uintptr_t leakAddress = SigScan(engine,
                    "4C 8B DC 55 57 41 56 49 8D AB ? ? ? ? 48 81 EC ? ? ? ? 48 8B 05 ? ? ? ? 48 33 C4 48 89 85 ? ? ? ? 48 8B 01 41 B6");

                if (leakAddress)
                {
                    DWORD oldProtect;
                    VirtualProtect((void*)leakAddress, 1, PAGE_EXECUTE_READWRITE, &oldProtect);
                    *(uint8_t*)leakAddress = 0xc3;
                    VirtualProtect((void*)leakAddress, 1, oldProtect, &oldProtect);
                    g_memLeakFixed = true;
                    Logger::Info("uefn", "memory leak fix applied at 0x%llx", (unsigned long long)leakAddress);
                }
            }

            // ---- open the Frontend level ----------------------------------------------------------------------
            // Everything is found at run time, nothing comes from the config:
            //   1. the engine string "ERROR: The map '%s' does not exist." is only used by the `open` command handler
            //   2. walk from that function to the virtual UEngine::Exec: it is the first function (the handler, or a
            //      caller up to 3 levels up) whose address sits in a vtable
            //   3. GEngine is the global pointer to an object whose vtable contains that slot
            // then Exec(GEngine, nullptr, L"open <map>", ar) is called. Exec(UWorld*, const TCHAR*, FOutputDevice&).
            using ExecFn = bool(__fastcall*)(void* engine, void* world, const wchar_t* command, void* outputDevice);

            constexpr size_t MaxSlots = 64;

            struct ExecTarget
            {
                uint64_t function = 0;
                uint64_t slots[MaxSlots] = {};
                size_t slotCount = 0;
            };

            bool IsEngineModule(const char* name)
            {
                for (const char* needle : {"engine", "unrealed", "fortnite"})
                {
                    size_t length = strlen(needle);
                    for (const char* p = name; *p; p++)
                    {
                        size_t i = 0;
                        while (i < length && p[i] && (char)tolower((unsigned char)p[i]) == needle[i])
                            i++;
                        if (i == length)
                            return true;
                    }
                }
                return false;
            }

            size_t EnumerateEngineModules(HMODULE* modules, size_t capacity)
            {
                HMODULE all[1024];
                DWORD needed = 0;
                if (!EnumProcessModules(GetCurrentProcess(), all, sizeof(all), &needed))
                    return 0;

                size_t count = 0;
                for (size_t i = 0; i < needed / sizeof(HMODULE) && i < 1024 && count < capacity; i++)
                {
                    char name[MAX_PATH];
                    if (GetModuleBaseNameA(GetCurrentProcess(), all[i], name, sizeof(name)) && (all[i] == GetModuleHandleA(nullptr) || IsEngineModule(name)))
                        modules[count++] = all[i];
                }
                return count;
            }

            void CollectSlots(uint64_t function, const HMODULE* modules, size_t moduleCount, ExecTarget& target)
            {
                target.slotCount = 0;
                for (size_t m = 0; m < moduleCount && target.slotCount < MaxSlots; m++)
                    target.slotCount += Patchfinder::FindPointersInRData(function, (uint64_t)modules[m], target.slots + target.slotCount,
                                                                         MaxSlots - target.slotCount);
            }

            bool FindExec(const HMODULE* modules, size_t moduleCount, ExecTarget& target)
            {
                uint64_t ref = 0, owner = 0;
                for (size_t m = 0; m < moduleCount && !ref; m++)
                {
                    ref = Patchfinder::FindStringRef(L"ERROR: The map '%s' does not exist.", (uint64_t)modules[m]);
                    if (ref)
                        owner = (uint64_t)modules[m];
                }

                if (!ref)
                {
                    Logger::Warn("uefn", "frontend: open command string not found");
                    return false;
                }

                uint64_t level[8] = {Patchfinder::FindFunctionStart(ref, owner)};
                size_t levelCount = level[0] ? 1 : 0;

                for (int depth = 0; depth < 4 && levelCount; depth++)
                {
                    uint64_t next[8] = {};
                    size_t nextCount = 0;

                    for (size_t i = 0; i < levelCount; i++)
                    {
                        CollectSlots(level[i], modules, moduleCount, target);
                        if (target.slotCount)
                        {
                            target.function = level[i];
                            Logger::Info("uefn", "frontend: exec at 0x%llx (%zu vtable slot(s)), found %d level(s) above the open handler",
                                         (unsigned long long)level[i], target.slotCount, depth);
                            return true;
                        }

                        uint64_t sites[8] = {};
                        size_t siteCount = Patchfinder::FindCallSites(level[i], owner, sites, 8);
                        for (size_t s = 0; s < siteCount && nextCount < 8; s++)
                        {
                            uint64_t caller = Patchfinder::FindFunctionStart(sites[s], owner);
                            bool known = !caller;
                            for (size_t k = 0; k < nextCount; k++)
                                known = known || next[k] == caller;
                            if (!known)
                                next[nextCount++] = caller;
                        }
                    }

                    memcpy(level, next, sizeof(level));
                    levelCount = nextCount;
                }

                Logger::Warn("uefn", "frontend: no virtual exec function above the open handler");
                return false;
            }

            // Plain data only so it can own the __try. True if [vtable, slot] is one run of code pointers.
            bool SlotBelongsToVtable(uint64_t vtable, uint64_t slot)
            {
                if (vtable > slot || slot - vtable > 0x1000 || (vtable & 7))
                    return false;

                __try
                {
                    for (uint64_t cursor = vtable; cursor <= slot; cursor += 8)
                        if (!PE::IsExecutable(*(uint64_t*)cursor))
                            return false;
                    return true;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            // Global pointer -> object -> vtable that carries one of the Exec slots.
            void* ReadEngineObject(uint64_t globalAddress, const ExecTarget& target)
            {
                __try
                {
                    uint64_t object = *(uint64_t*)globalAddress;
                    if (!object || (object & 7) || object < 0x10000 || !PE::IsReadable((void*)object, sizeof(void*)))
                        return nullptr;

                    uint64_t vtable = *(uint64_t*)object;
                    if (!vtable)
                        return nullptr;

                    for (size_t i = 0; i < target.slotCount; i++)
                        if (SlotBelongsToVtable(vtable, target.slots[i]))
                            return (void*)object;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }
                return nullptr;
            }

            void* FindEngine(const HMODULE* modules, size_t moduleCount, const ExecTarget& target)
            {
                for (size_t m = 0; m < moduleCount; m++)
                {
                    auto data = PE::GetSection(".data", (uint64_t)modules[m]);
                    if (!data)
                        continue;

                    uint64_t begin = ((uint64_t)modules[m] + data->VirtualAddress + 7) & ~7ull;
                    uint64_t end = (uint64_t)modules[m] + data->VirtualAddress + data->Misc.VirtualSize;

                    for (uint64_t address = begin; address + 8 <= end; address += 8)
                        if (void* object = ReadEngineObject(address, target))
                            return object;
                }
                return nullptr;
            }

            void NoOpOutputDevice() {}

            // Minimal FOutputDevice: a vtable of no-ops. Every virtual (dtor, Serialize, Flush...) just returns.
            struct FakeOutputDevice
            {
                void** vtable;
                uint8_t padding[56];
            };

            bool CallExec(ExecFn exec, void* engine, const wchar_t* command)
            {
                static void* vtable[48];
                static FakeOutputDevice device;
                for (auto& slot : vtable)
                    slot = (void*)&NoOpOutputDevice;
                device.vtable = vtable;
                memset(device.padding, 0, sizeof(device.padding));

                __try
                {
                    return exec(engine, nullptr, command, &device);
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            DWORD WINAPI OpenFrontendThread(LPVOID)
            {
                // wait until the redirect did its first swap, then give the editor a moment to settle
                for (int i = 0; i < 6000 && CurlFallback::RedirectedCount == 0; i++)
                    Sleep(100);
                if (CurlFallback::RedirectedCount == 0)
                {
                    Logger::Warn("uefn", "no request was redirected, frontend not opened");
                    return 0;
                }
                Sleep(Options::UefnOpenDelayMs > 0 ? (DWORD)Options::UefnOpenDelayMs : 0);

                SetStage("uefn:find exec");
                HMODULE modules[256];
                size_t moduleCount = EnumerateEngineModules(modules, 256);

                static ExecTarget target;
                void* engine = nullptr;
                if (!FindExec(modules, moduleCount, target) || !(engine = FindEngine(modules, moduleCount, target)))
                {
                    Logger::Warn("uefn", "frontend: %s", engine ? "exec not found" : "GEngine not found, frontend not opened");
                    return 0;
                }

                std::wstring command = L"open " + Options::UefnFrontendMap;
                SetStage("uefn:open frontend");
                Logger::Info("uefn", "frontend: executing '%ls' (exec 0x%llx, GEngine 0x%llx)", command.c_str(),
                             (unsigned long long)target.function, (unsigned long long)engine);

                bool handled = CallExec((ExecFn)target.function, engine, command.c_str());
                Logger::Info("uefn", "frontend: open command %s", handled ? "handled" : "returned false or faulted");
                return 0;
            }

            DWORD WINAPI BackgroundPollThread(LPVOID)
            {
                for (int i = 0; i < 600; i++)
                {
                    ApplyMemoryFixes();

                    HMODULE eos = GetModuleHandleA("EOSSDK-Win64-Shipping.dll");
                    if (!eos) eos = GetModuleHandleA("EOSSDK-Win64-Shipping");

                    HMODULE engine = GetModuleHandleA("UnrealEditorFortnite-Engine-Win64-Shipping.dll");
                    if (!engine) engine = GetModuleHandleA("UnrealEditorFortnite-Win64-Shipping.exe");
                    if (!engine) engine = GetModuleHandleA(nullptr);

                    if (engine && eos)
                        break;

                    Sleep(100);
                }
                return 0;
            }
        }

        void Init()
        {
            Logger::Info("uefn", "redirection engine starting, target backend %ls", Options::BackendUrl.c_str());

            AutoEnableCurlInIniFiles();

            HMODULE engine = GetModuleHandleA("UnrealEditorFortnite-Engine-Win64-Shipping.dll");
            if (!engine) engine = GetModuleHandleA("UnrealEditorFortnite-Win64-Shipping.exe");
            if (!engine) engine = GetModuleHandleA(nullptr);

            HMODULE eos = GetModuleHandleA("EOSSDK-Win64-Shipping.dll");
            if (!eos) eos = GetModuleHandleA("EOSSDK-Win64-Shipping");
            if (!eos) eos = LoadLibraryA("EOSSDK-Win64-Shipping.dll");

            bool hooked = CurlFallback::Install((uint64_t)engine, eos);

            ApplyMemoryFixes();

            if (hooked)
                Logger::Info("uefn", "redirection active and ready");
            else
                Logger::Warn("uefn", "waiting for uefn modules to load in background");

            CreateThread(nullptr, 0, BackgroundPollThread, nullptr, 0, nullptr);

            if (Options::UefnOpenFrontend)
                CreateThread(nullptr, 0, OpenFrontendThread, nullptr, 0, nullptr);
        }
    }
}

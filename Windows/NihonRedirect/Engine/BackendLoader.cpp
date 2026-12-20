#include "BackendLoader.h"
#include "Logger.h"
#include <string>

namespace Nihon
{
    namespace BackendLoader
    {
        namespace
        {
            using StartFn = int(__cdecl*)(int);
            using StopFn = int(__cdecl*)();

            HMODULE g_backend = nullptr;
            StopFn g_stop = nullptr;

            std::wstring SiblingPath(HMODULE self, const wchar_t* fileName)
            {
                wchar_t buffer[MAX_PATH]{};
                DWORD length = GetModuleFileNameW(self, buffer, MAX_PATH);
                if (length == 0 || length >= MAX_PATH)
                    return L"";
                std::wstring path(buffer, length);
                size_t slash = path.find_last_of(L"\\/");
                return (slash == std::wstring::npos ? L"" : path.substr(0, slash + 1)) + fileName;
            }
        }

        int Start(HMODULE self, int requestedPort)
        {
            std::wstring path = SiblingPath(self, L"NihonBackend.dll");
            if (path.empty())
                return -2;

            g_backend = LoadLibraryW(path.c_str());
            if (!g_backend)
            {
                Logger::Warn("backend", "nihonbackend.dll not found next to module, skipping");
                return -3;
            }

            auto start = reinterpret_cast<StartFn>(GetProcAddress(g_backend, "NihonBackendStart"));
            g_stop = reinterpret_cast<StopFn>(GetProcAddress(g_backend, "NihonBackendStop"));
            if (!start || !g_stop)
            {
                FreeLibrary(g_backend);
                g_backend = nullptr;
                Logger::Error("backend", "nihonbackend.dll missing expected exports");
                return -4;
            }

            int bound = start(requestedPort);
            if (bound > 0)
                Logger::Info("backend", "nihonbackend listening on port %d", bound);
            else
                Logger::Error("backend", "nihonbackend failed to start");

            return bound;
        }

        void Stop()
        {
            if (g_stop)
                g_stop();
            g_stop = nullptr;
        }
    }
}

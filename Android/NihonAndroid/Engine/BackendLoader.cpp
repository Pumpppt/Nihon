#include "BackendLoader.h"
#include "Logger.h"
#include "Options.h"
#include <dlfcn.h>
#include <string>

namespace Nihon
{
    namespace BackendLoader
    {
        namespace
        {
            using StartFn = int (*)(int);
            using StopFn = int (*)();

            void* g_backend = nullptr;
            StopFn g_stop = nullptr;
        }

        int Start(int requestedPort)
        {
            std::string dir = Options::ModuleDirectory();
            std::string path = dir.empty() ? "libnihonbackend.so" : (dir + "libnihonbackend.so");

            g_backend = dlopen(path.c_str(), RTLD_NOW);
            if (!g_backend)
                g_backend = dlopen("libnihonbackend.so", RTLD_NOW);

            if (!g_backend)
            {
                Logger::Warn("backend", "libnihonbackend.so not found, skipping embedded backend");
                return -3;
            }

            auto start = reinterpret_cast<StartFn>(dlsym(g_backend, "NihonBackendStart"));
            g_stop = reinterpret_cast<StopFn>(dlsym(g_backend, "NihonBackendStop"));
            if (!start || !g_stop)
            {
                dlclose(g_backend);
                g_backend = nullptr;
                Logger::Error("backend", "libnihonbackend.so missing expected exports");
                return -4;
            }

            int bound = start(requestedPort);
            if (bound > 0)
                Logger::Info("backend", "libnihonbackend listening on port %d", bound);
            else
                Logger::Error("backend", "libnihonbackend failed to start");

            return bound;
        }

        void Stop()
        {
            if (g_stop)
                g_stop();
            g_stop = nullptr;
            if (g_backend)
                dlclose(g_backend);
            g_backend = nullptr;
        }
    }
}

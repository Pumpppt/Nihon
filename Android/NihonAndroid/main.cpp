#include <atomic>
#include <cstdio>
#include <pthread.h>
#include "CrashReporter/CrashReporter.h"
#include "Engine/BackendLoader.h"
#include "Engine/Logger.h"
#include "Engine/Options.h"
#include "Engine/Redirection.h"
#include "FortniteGame/Hooks.h"

namespace
{
    std::atomic<bool> g_started{false};

    void* BootstrapThread(void*)
    {
        Nihon::Options::Load();

        if (Nihon::Options::LogFile)
        {
            std::string dir = Nihon::Options::Directory();
            if (!dir.empty())
                Nihon::Logger::OpenFile((dir + "NihonRedirect.log").c_str());
        }

        Nihon::Redirection::Prepare();

        if (Nihon::Options::CrashReporter)
        {
            char context[256];
            snprintf(context, sizeof(context), "nihon android redirect, backend %s, mode %d",
                     Nihon::Options::BackendUrl.c_str(), (int)Nihon::Options::Mode);
            Nihon::CrashReporter::SetContext(context);
            Nihon::CrashReporter::Register();
        }

        Nihon::Logger::Info("init", "nihon android redirect starting");

        if (!Nihon::Options::BackendUseExternal)
        {
            int port = Nihon::BackendLoader::Start(Nihon::Options::BackendPort);
            if (port <= 0)
                Nihon::Logger::Warn("init", "embedded backend unavailable, redirecting to %s",
                                    Nihon::Options::BackendUrl.c_str());
        }

        Nihon::Hooks::Init();
        return nullptr;
    }
}

__attribute__((constructor))
static void NihonOnLoad()
{
    if (g_started.exchange(true))
        return;

    pthread_t ptid{};
    if (pthread_create(&ptid, nullptr, BootstrapThread, nullptr) == 0)
        pthread_detach(ptid);
}

__attribute__((destructor))
static void NihonOnUnload()
{
    Nihon::CrashReporter::Unregister();
    Nihon::BackendLoader::Stop();
}

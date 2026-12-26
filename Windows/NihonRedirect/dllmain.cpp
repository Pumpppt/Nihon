#include <windows.h>
#include <cstdio>
#include "Engine/BackendLoader.h"
#include "Engine/GameserverBridge.h"
#include "Engine/Options.h"
#include "Engine/Logger.h"
#include "Engine/Redirection.h"
#include "Engine/CertHooks.h"
#include "Engine/Dumper.h"
#include "CrashReporter/Public/CrashReporter.h"
#include "FortniteGame/Hooks.h"
#include "FortniteGame/UEFN/UEFN.h"
#include "RocketGame/Hooks.h"
#include "ShooterGame/Hooks.h"
#include "ProjectPlaytime/Hooks.h"

namespace
{
    HMODULE g_self = nullptr;

    DWORD WINAPI Bootstrap(LPVOID)
    {
        Nihon::Options::Load();

        if (Nihon::Options::LogFile)
            Nihon::Logger::OpenFile((Nihon::Options::Directory() + L"Nihon.log").c_str());

        if (Nihon::Options::Console)
        {
            AllocConsole();
            SetConsoleTitleA("Nihon");

            FILE* file;
            freopen_s(&file, "CONOUT$", "w+", stdout);

            Nihon::Logger::ConsoleEnabled = true;
        }

        Nihon::Redirection::Prepare();
        if (Nihon::Options::Mode != Nihon::RedirectMode::Dumper)
            Nihon::CertHooks::Install();
        Nihon::GameserverBridge::Init(g_self);

        if (Nihon::Options::CrashReporter)
        {
            char context[256];
            snprintf(context, sizeof(context), "nihon, backend %ls, mode %d", Nihon::Options::BackendUrl.c_str(),
                     (int)Nihon::Options::Mode);
            FCrashReporter::SetContext(context);
            FCrashReporter::Register();
        }

        Nihon::Logger::Info("init", "nihon starting (dir=%ls, console=%s, external=%s, backend=%ls)",
                            Nihon::Options::Directory().c_str(),
                            Nihon::Options::Console ? "true" : "false",
                            Nihon::Options::BackendUseExternal ? "true" : "false",
                            Nihon::Options::BackendUrl.c_str());

        if (Nihon::Options::RedType == Nihon::RedirectType::UEFN)
            Nihon::UEFN::Init();
        else if (Nihon::Options::RedType == Nihon::RedirectType::RocketLeague)
            Nihon::RocketGame::Init();
        else if (Nihon::Options::RedType == Nihon::RedirectType::Valorant)
            Nihon::ShooterGame::Init();
        else if (Nihon::Options::RedType == Nihon::RedirectType::ProjectPlaytime)
            Nihon::ProjectPlaytime::Init();
        else
            Nihon::Hooks::Init();

        if (Nihon::Options::Mode == Nihon::RedirectMode::Dumper)
        {
            Nihon::Logger::Info("init", "dumper mode active, embedded backend skipped");
        }
        else if (Nihon::Options::BackendUseExternal)
        {
            Nihon::Logger::Info("init", "external backend configured at %ls, embedded backend skipped",
                                 Nihon::Options::BackendUrl.c_str());
        }
        else
        {
            int backendPort = Nihon::BackendLoader::Start(g_self, Nihon::Options::BackendPort);
            if (backendPort <= 0)
                Nihon::Logger::Warn("init", "embedded backend unavailable, redirecting straight to configured url");
        }

        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
    {
        g_self = module;
        DisableThreadLibraryCalls(module);

        Nihon::Options::ManualMapping
            ? (void)Bootstrap(nullptr)
            : (void)CreateThread(nullptr, 0, Bootstrap, nullptr, 0, nullptr);
        break;
    }
    case DLL_PROCESS_DETACH:
        Nihon::GameserverBridge::Shutdown();
        Nihon::Dumper::Shutdown();
        FCrashReporter::Unregister();
        Nihon::BackendLoader::Stop();
        break;
    }
    return TRUE;
}

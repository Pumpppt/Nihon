#include "GameserverBridge.h"
#include "Options.h"
#include "Logger.h"
#include <atomic>

#ifdef _WIN64
#ifdef NIHON_PLAYTIME_BUILD
#ifdef NIHON_CLIENT_BUILD
#include "../../NihonGameserver/ProjectPlaytime/NihonClient/Core/Logger.h"
#include "../../NihonGameserver/ProjectPlaytime/NihonClient/Console/ConsoleUnlocker.h"
#else
#include "../../NihonGameserver/ProjectPlaytime/Nihon/Core/Logger.h"
#include "../../NihonGameserver/ProjectPlaytime/Nihon/Server/GameServer.h"
#include "../../NihonGameserver/ProjectPlaytime/Nihon/GUI/NihonGUI.h"
#endif
#elif defined(NIHON_VALORANT_BUILD)
#ifdef NIHON_CLIENT_BUILD
#include "../../NihonGameserver/Valorant/NihonClient/Core/Logger.h"
#include "../../NihonGameserver/Valorant/NihonClient/Console/ConsoleUnlocker.h"
#else
#include "../../NihonGameserver/Valorant/Nihon/Core/Logger.h"
#include "../../NihonGameserver/Valorant/Nihon/Server/GameServer.h"
#include "../../NihonGameserver/Valorant/Nihon/GUI/NihonGUI.h"
#endif
#else
#ifdef NIHON_CLIENT_BUILD
#include "../../NihonGameserver/RocketLeague/NihonClient/Core/Logger.h"
#include "../../NihonGameserver/RocketLeague/NihonClient/Console/ConsoleUnlocker.h"
#else
#include "../../NihonGameserver/RocketLeague/Nihon/Core/Logger.h"
#include "../../NihonGameserver/RocketLeague/Nihon/Server/GameServer.h"
#include "../../NihonGameserver/RocketLeague/Nihon/GUI/NihonGUI.h"
#endif
#endif
#endif

namespace Nihon
{
    namespace GameserverBridge
    {
        namespace
        {
            HMODULE g_self = nullptr;
            std::atomic<bool> g_started{ false };
        }

        void Init(HMODULE self)
        {
            g_self = self;
        }

        void NotifyClientLoggedIn(const char* source)
        {
            if (!Options::GameserverEnabled)
                return;

            if (g_started.exchange(true))
                return;

#ifdef _WIN64
#ifdef NIHON_PLAYTIME_BUILD
#ifdef NIHON_CLIENT_BUILD
            if (Options::RedType == RedirectType::ProjectPlaytime)
            {
                Logger::Info("client", "project playtime redirect ready (%s), initializing console unlocker", source ? source : "redirect");
                NihonConsole::Logger::Init(g_self, false, Options::LogFile);
                NihonConsole::ConsoleUnlocker::Start(g_self);
            }
#else
            if (Options::RedType == RedirectType::ProjectPlaytime)
            {
                Logger::Info("gameserver", "project playtime redirect ready (%s), scheduling gameserver init", source ? source : "redirect");
                CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                    NihonGS::Logger::Init(g_self, Options::LogFile);
                    NihonGS::NihonGUI::Start(g_self);
                    NihonGS::GameServer::Init(g_self);
                    return 0;
                }, nullptr, 0, nullptr);
            }
#endif
#elif defined(NIHON_VALORANT_BUILD)
#ifdef NIHON_CLIENT_BUILD
            if (Options::RedType == RedirectType::Valorant)
            {
                Logger::Info("client", "valorant redirect ready (%s), initializing console unlocker", source ? source : "redirect");
                NihonConsole::Logger::Init(g_self, false, Options::LogFile);
                NihonConsole::ConsoleUnlocker::Start(g_self);
            }
#else
            if (Options::RedType == RedirectType::Valorant)
            {
                Logger::Info("gameserver", "valorant redirect ready (%s), scheduling gameserver init", source ? source : "redirect");
                CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                    NihonGS::Logger::Init(g_self, Options::LogFile);
                    if (!NihonGS::GameServer::IsClientRole())
                        NihonGS::NihonGUI::Start(g_self);
                    NihonGS::GameServer::Init(g_self);
                    return 0;
                }, nullptr, 0, nullptr);
            }
#endif
#else
#ifdef NIHON_CLIENT_BUILD
            if (Options::RedType == RedirectType::RocketLeague)
            {
                Logger::Info("client", "client logged in (%s), initializing console unlocker", source ? source : "redirect");
                NihonConsole::Logger::Init(g_self, Options::Console, Options::LogFile);
                NihonConsole::ConsoleUnlocker::Start(g_self);
            }
#else
            if (Options::RedType == RedirectType::RocketLeague)
            {
                Logger::Info("gameserver", "client logged in (%s), scheduling gameserver init", source ? source : "redirect");
                CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                    Sleep(2500);
                    NihonGS::Logger::Init(g_self, Options::LogFile);
                    NihonGS::GameServer::Start(g_self);
                    NihonGS::NihonGUI::Start(g_self);
                    return 0;
                }, nullptr, 0, nullptr);
            }
#endif
#endif
#endif
        }

        void Shutdown()
        {
#ifdef _WIN64
            if (g_started.exchange(false))
            {
#ifdef NIHON_CLIENT_BUILD
                NihonConsole::ConsoleUnlocker::Stop();
                NihonConsole::Logger::Shutdown();
#elif defined(NIHON_VALORANT_BUILD) || defined(NIHON_PLAYTIME_BUILD)
                NihonGS::NihonGUI::Stop();
                NihonGS::GameServer::Shutdown();
                NihonGS::Logger::Shutdown();
#else
                NihonGS::NihonGUI::Stop();
                NihonGS::GameServer::Stop();
                NihonGS::Logger::Shutdown();
#endif
            }
#endif
        }
    }
}

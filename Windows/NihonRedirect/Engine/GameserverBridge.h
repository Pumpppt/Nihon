#pragma once
#include <windows.h>

namespace Nihon
{
    namespace GameserverBridge
    {
        void Init(HMODULE self);
        void NotifyClientLoggedIn(const char* source);
        void Shutdown();
    }
}

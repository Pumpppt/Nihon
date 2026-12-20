#pragma once
#include <windows.h>

namespace Nihon
{
    namespace BackendLoader
    {
        int Start(HMODULE self, int requestedPort);
        void Stop();
    }
}

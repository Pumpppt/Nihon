#pragma once

namespace Nihon
{
    namespace RocketGame
    {
        void Init();

        // Called the first time a vtable redirect was read back correctly.
        void NotifyRedirectVerified(bool isEos);
    }
}

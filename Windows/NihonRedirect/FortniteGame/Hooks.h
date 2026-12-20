#pragma once

namespace Nihon
{
    namespace Hooks
    {
        void Init();

        // Called by the redirect code the first time a vtable redirect was read back correctly. That is the
        // signal that the curl stop-gap for the same module is no longer needed.
        void NotifyRedirectVerified(bool isEos);
    }
}

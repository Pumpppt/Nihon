#pragma once
#include <cstdint>

namespace Nihon
{
    namespace Dumper
    {
        // Creates the session dump directory next to the DLL and starts the background flush thread.
        void Init(const char* gameTag);

        // Stops the flush thread and writes any remaining captured exchanges to disk.
        void Shutdown();

        // Intercepts curl_easy_setopt(handle, option, value) when Options::Mode == RedirectMode::Dumper.
        // Returns the value to pass to the original curl_easy_setopt (either `value` unchanged or a proxy callback).
        void* OnCurlSetopt(void* handle, uint32_t option, void* value);
    }
}

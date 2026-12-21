#pragma once
#include <cstdint>

namespace Nihon
{
    namespace Dumper
    {

        void Init(const char* gameTag);

        void Shutdown();

        void* OnCurlSetopt(void* handle, uint32_t option, void* value);
    }
}

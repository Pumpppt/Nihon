#pragma once
#include <cstddef>
#include <cstdint>

namespace Nihon
{
    namespace CrashReporter
    {
        void SetContext(const char* context);
        void AddKnownRegion(const char* name, const void* base, size_t size);
        void Register();
        void Unregister();
    }
}

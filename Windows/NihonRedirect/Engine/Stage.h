#pragma once

namespace Nihon
{
    // Last thing the hook code was doing. A plain pointer to a string literal, so the crash reporter can read it
    // from a faulting thread without taking any lock.
    inline const char* volatile Stage = "init";

    inline void SetStage(const char* stage)
    {
        Stage = stage;
    }
}

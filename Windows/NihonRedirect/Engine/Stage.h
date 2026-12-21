#pragma once

namespace Nihon
{

    inline const char* volatile Stage = "init";

    inline void SetStage(const char* stage)
    {
        Stage = stage;
    }
}

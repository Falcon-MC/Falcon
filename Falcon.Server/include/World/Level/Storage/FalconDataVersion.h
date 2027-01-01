#pragma once

#include <cstdint>

namespace FalconDataVersion {
    // 2: liquids saved as still blocks only; 3: mobs saved with their effects
    const int64_t CURRENT = 3;
    const int64_t STILL_LIQUIDS = 2;
    const int64_t MOB_EFFECTS = 3;
    const char *const TAG = "FalconDataVersion";
}

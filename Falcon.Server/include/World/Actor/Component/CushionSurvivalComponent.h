#pragma once

#include <cstdint>

struct CushionSurvivalComponent {
    // until a cushion looks again for the block that holds it
    int32_t mTicksToCheck = 0;
};

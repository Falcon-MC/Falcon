#pragma once

#include <cstdint>

struct AgeableComponent {
    static constexpr bool in_place_delete = true;

    int32_t mAgeTicks = 0;
    // the game counts up from a negative age and stays at 0 once the mob is grown
    bool mGrown = false;
    // a golden dandelion holds the growth until another one starts it again
    bool mPaused = false;
};

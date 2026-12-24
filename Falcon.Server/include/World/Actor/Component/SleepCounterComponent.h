#pragma once

#include <cstdint>

struct SleepCounterComponent {
    static constexpr bool in_place_delete = true;

    // ticks asleep, up to the hundred that let the night pass
    int16_t mTicks = 0;
};

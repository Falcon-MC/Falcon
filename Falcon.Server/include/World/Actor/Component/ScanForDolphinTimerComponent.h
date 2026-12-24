#pragma once

#include <cstdint>

// swimming ticks left before a player looks for a dolphin again
struct ScanForDolphinTimerComponent {
    static constexpr int32_t INTERVAL_TICKS = 60;

    int32_t mTicks = INTERVAL_TICKS;
};

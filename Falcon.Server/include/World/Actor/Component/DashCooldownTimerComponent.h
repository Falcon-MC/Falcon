#pragma once

#include <cstdint>

// present while a mount cannot dash again: the ticks left
struct DashCooldownTimerComponent {
    int32_t mTicks = 0;
};

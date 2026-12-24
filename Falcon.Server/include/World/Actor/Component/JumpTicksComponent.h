#pragma once

#include <cstdint>

// present while a hop is drawn: the ticks since it started
struct JumpTicksComponent {
    int32_t mTicks = 0;
};

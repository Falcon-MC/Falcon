#pragma once

#include <cstdint>

// on a gliding player: the server tick its glide began on
struct ElytraFlightTimeTicksComponent {
    int64_t mStartTick = 0;
};

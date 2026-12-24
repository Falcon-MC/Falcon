#pragma once

#include <cstdint>

// present while a hop is drawn: the ticks its viewers spread it over
struct ActorDataJumpDurationComponent {
    int8_t mTicks = 0;
};

#pragma once

#include <cstdint>

// present while minecraft:heartbeat is active
struct HeartbeatServerComponent {
    // what the viewers play the heartbeat at
    int32_t mIntervalTicks = 0;
};

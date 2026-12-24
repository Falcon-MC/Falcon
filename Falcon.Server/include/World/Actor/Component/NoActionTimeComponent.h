#pragma once

#include <cstdint>

struct NoActionTimeComponent {
    static constexpr bool in_place_delete = true;

    // ticks since something hurt the mob or a player came near: minecraft:despawn and inactivity_timer read it
    int32_t mTicks = 0;
};

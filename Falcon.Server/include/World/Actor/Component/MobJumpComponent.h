#pragma once

#include <cstdint>

struct MobJumpComponent {
    static constexpr bool in_place_delete = true;

    // ticks before the mob can leave the ground again; a tick without a jump asked clears it
    int32_t mNoJumpDelay = 0;
};

#pragma once

#include <cstdint>

struct InteractComponent {
    static constexpr bool in_place_delete = true;

    // ticks before the next interaction that has a cooldown of its own
    int16_t mCooldownCounter = 0;
};

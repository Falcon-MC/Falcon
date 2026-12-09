#pragma once

#include <cstdint>

struct PortalCooldownDurationComponent {
    static constexpr bool in_place_delete = true;

    // ticks before a portal can take the actor again
    int32_t mCooldown = 0;
};

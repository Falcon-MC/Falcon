#pragma once

#include <cstdint>

struct PortalCooldownDurationComponent {
    static constexpr bool in_place_delete = true;

    // what the cooldown starts from; it runs out of the portal only
    int32_t mCooldownDuration = 300;
    // ticks before a portal can take the actor again
    int32_t mCooldown = 0;
    int32_t mTimeInPortal = 0;
    // ticks a portal needs to take the actor: at once unless it is a player
    int32_t mWaitTime = 0;
};

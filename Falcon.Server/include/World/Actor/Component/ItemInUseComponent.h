#pragma once

#include "Protocol/Types/ItemStack.h"

#include <chrono>
#include <cstdint>

// what the player eats, draws or holds up; the UsingItem flag says whether it still does
struct ItemInUseComponent {
    static constexpr bool in_place_delete = true;

    ItemStack mItem;
    int64_t mStartTick = 0;
    int32_t mDurationTicks = 0;
    // the client times the use on its own clock, whatever this server's tick rate
    std::chrono::steady_clock::time_point mStartTime;
    int32_t mSlot = -1;
    bool mOffhand = false;
    bool mClientStarted = false;
};

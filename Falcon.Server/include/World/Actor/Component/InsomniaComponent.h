#pragma once

#include <cstdint>

struct InsomniaComponent {
    static constexpr bool in_place_delete = true;

    // since the player last slept
    int32_t mTicks = 1;
};

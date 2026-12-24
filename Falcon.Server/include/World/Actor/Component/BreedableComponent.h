#pragma once

#include <cstdint>

struct BreedableComponent {
    static constexpr bool in_place_delete = true;

    int32_t mLoveTicks = 0;
    int32_t mBreedCooldown = 0;
    // the player whose food started the love, -1 for none
    int64_t mLoveCause = -1;
};

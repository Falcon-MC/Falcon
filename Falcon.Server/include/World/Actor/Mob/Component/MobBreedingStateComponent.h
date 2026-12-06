#pragma once

#include <cstdint>

struct MobBreedingStateComponent {
    static constexpr bool in_place_delete = true;

    int32_t mLoveTicks = 0;
    int32_t mBreedCooldown = 0;
    int32_t mAgeTicks = 0;
};

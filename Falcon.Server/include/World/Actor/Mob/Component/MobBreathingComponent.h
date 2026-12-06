#pragma once

#include <cstdint>

struct MobBreathingComponent {
    static constexpr bool in_place_delete = true;
    static constexpr int32_t UNSET_AIR_SUPPLY = INT32_MIN;

    int32_t mAirSupply = UNSET_AIR_SUPPLY;
};

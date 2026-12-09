#pragma once

#include <cstdint>

struct BreathableComponent {
    static constexpr bool in_place_delete = true;
    // a mob that never breathed yet: its supply is the definition's total, which component groups can change
    static constexpr int32_t UNSET_AIR_SUPPLY = INT32_MIN;

    // ticks of air left; the minecraft:breathable settings stay in the entity definition
    int32_t mAirSupply = UNSET_AIR_SUPPLY;
};

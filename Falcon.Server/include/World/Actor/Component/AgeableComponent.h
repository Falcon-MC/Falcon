#pragma once

#include <cstdint>

struct AgeableComponent {
    static constexpr bool in_place_delete = true;

    int32_t mAgeTicks = 0;
};

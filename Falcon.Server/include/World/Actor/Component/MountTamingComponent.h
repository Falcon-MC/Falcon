#pragma once

#include <cstdint>

struct MountTamingComponent {
    static constexpr bool in_place_delete = true;

    int32_t mTemper = 0;
};

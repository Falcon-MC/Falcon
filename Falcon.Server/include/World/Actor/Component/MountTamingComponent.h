#pragma once

#include <cstdint>

struct MountTamingComponent {
    static constexpr bool in_place_delete = true;

    // below 0 until it is rolled between the bounds of the definition
    int32_t mTemper = -1;
    // since a player sits on it: it makes up its mind every three seconds
    int32_t mTicks = 0;
};

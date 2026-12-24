#pragma once

#include <cstdint>

// the inputs /inputpermission and scripts took from a player: one bit per InputPermissionCategory value, set when
// locked, as the client receives them
struct ClientInputLockComponent {
    static constexpr bool in_place_delete = true;

    uint32_t mLocks = 0;
};

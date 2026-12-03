#pragma once

#include <cstdint>

struct ActorOwnerComponent {
    static constexpr bool in_place_delete = true;

    int64_t mUniqueId = -1;
};

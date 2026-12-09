#pragma once

#include <cstdint>

struct ActorUniqueIDComponent {
    static constexpr bool in_place_delete = true;

    int64_t mActorUniqueId = -1;
};

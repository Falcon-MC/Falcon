#pragma once

#include <cstdint>

struct ActorGameTypeComponent {
    static constexpr bool in_place_delete = true;

    int32_t mGameType = 0;
};

#pragma once

#include <cstdint>

struct RuntimeIDComponent {
    static constexpr bool in_place_delete = true;

    uint64_t mRuntimeId = 0;
};

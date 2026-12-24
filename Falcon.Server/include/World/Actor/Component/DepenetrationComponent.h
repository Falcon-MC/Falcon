#pragma once

#include <cstdint>

// survives between moves: a box that stays inside a shape stops being pushed out after the second move
struct DepenetrationComponent {
    uint32_t mFlags = 0;
};

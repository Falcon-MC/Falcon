#pragma once

#include <cstdint>

// present while a bribed mob refuses another bribe
struct BribeableComponent {
    int32_t mBribeTicks = 0;
};

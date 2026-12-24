#pragma once

#include <cstdint>
#include <vector>

struct GiveableComponent {
    // by trigger of minecraft:giveable, the tick it takes an item again
    std::vector<int64_t> mNextGives;
};

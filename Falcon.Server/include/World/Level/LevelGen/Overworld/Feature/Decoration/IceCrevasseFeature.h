#pragma once

#include <cstdint>
#include <random>

class BlockManager;

namespace IceCrevasseFeature {
    bool place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);
}

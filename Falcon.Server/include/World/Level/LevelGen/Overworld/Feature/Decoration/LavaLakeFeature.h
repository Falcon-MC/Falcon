#pragma once

#include <cstdint>
#include <random>

class BlockManager;

// a lava lake: a few ellipsoids dug in the ground, lava in their lower half, stone around them
namespace LavaLakeFeature {
    bool place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);
}

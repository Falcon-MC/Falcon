#pragma once

#include <cstdint>
#include <random>

class BlockManager;

// a dungeon: a cobblestone room with one to five openings, its spawner and up to two chests
namespace MonsterRoomFeature {
    bool place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random);
}

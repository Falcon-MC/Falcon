#pragma once

#include "World/Level/Block/BlockState.h"

#include <cstdint>

// what the path search reads of a block, whatever the mob
namespace BlockPathTraits {
    inline constexpr uint32_t AIR = 1u << 0;
    // the block's own material; a waterlogged block keeps its own
    inline constexpr uint32_t WATER = 1u << 1;
    inline constexpr uint32_t LAVA = 1u << 2;
    inline constexpr uint32_t FIRE = 1u << 3;
    inline constexpr uint32_t PORTAL = 1u << 4;
    inline constexpr uint32_t BLOCKS_MOTION = 1u << 5;
    // solid and opaque: water over it is the bed of the water to a swimmer
    inline constexpr uint32_t BED = 1u << 6;
    // a body goes through it, whatever its shape
    inline constexpr uint32_t PATHABLE = 1u << 7;
    inline constexpr uint32_t DOOR = 1u << 8;
    inline constexpr uint32_t IRON_DOOR = 1u << 9;
    inline constexpr uint32_t TRAPDOOR = 1u << 10;
    inline constexpr uint32_t FENCE_GATE = 1u << 11;
    // a door, a gate or a trapdoor that is open
    inline constexpr uint32_t OPEN = 1u << 12;
    // fences and walls
    inline constexpr uint32_t FENCE = 1u << 13;
    inline constexpr uint32_t STAIRS = 1u << 14;
    inline constexpr uint32_t CARPET = 1u << 15;
    // chests, carpets and dried kelp: the game marks the ground they cover
    inline constexpr uint32_t COVERING = 1u << 16;
    inline constexpr uint32_t CACTUS = 1u << 17;
    // avoid_damage_blocks keeps away from cacti, fires, magma and lit campfires; not from berry bushes
    inline constexpr uint32_t HARMFUL = 1u << 18;
    inline constexpr uint32_t MAGMA = 1u << 19;
    // magma and lit campfires
    inline constexpr uint32_t HOT = 1u << 20;
    inline constexpr uint32_t HONEY = 1u << 21;
    inline constexpr uint32_t POWDER_SNOW = 1u << 22;
    inline constexpr uint32_t SCAFFOLDING = 1u << 23;
    // in no one's way when the search measures the room over a block
    inline constexpr uint32_t SHELF = 1u << 24;

    // for the states of a chunk's palette, main thread only
    uint32_t of(const BlockState &state);
}

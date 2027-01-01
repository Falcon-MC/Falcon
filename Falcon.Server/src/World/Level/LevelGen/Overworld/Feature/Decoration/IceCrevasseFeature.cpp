#include "World/Level/LevelGen/Overworld/Feature/Decoration/IceCrevasseFeature.h"

#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/FeatureRandom.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {
    constexpr int32_t HALF_LENGTH = 8;
    constexpr int32_t HALF_WIDTH = 2;
    constexpr int32_t TWIST = 4;
    constexpr int32_t MIN_FOOTPRINT = 10;
    constexpr int32_t FLOOR_RANGE = 2;
    constexpr int32_t RADIUS = HALF_LENGTH + HALF_WIDTH + TWIST;
    constexpr int32_t SIDE = RADIUS * 2 + 1;
    constexpr int16_t NO_FLOOR = LevelChunk::MIN_Y - 1;

    bool canCarve(const BlockState &state) {
        return state.mName == "minecraft:stone" || state.mName == "minecraft:deepslate"
               || state.mName == "minecraft:tuff" || state.mName == "minecraft:packed_ice"
               || state.mName == "minecraft:calcite";
    }

    int16_t findFloor(BlockManager &blocks, int32_t x, int32_t y, int32_t z) {
        constexpr int32_t OFFSETS[] = {0, 1, -1, FLOOR_RANGE, -FLOOR_RANGE};
        for (const int32_t offset: OFFSETS) {
            const int32_t floor = y + offset;
            if (floor <= LevelChunk::MIN_Y || floor >= LevelChunk::MAX_Y)
                continue;

            if (canCarve(blocks.getBlockAt(x, floor, z))
                && DecorationSupport::isAir(blocks.getBlockAt(x, floor + 1, z))
                && DecorationSupport::getBiomeAt(blocks.getLevel(), x, floor, z) == BiomeIds::ICE_CAVES)
                return static_cast<int16_t>(floor);
        }
        return NO_FLOOR;
    }

    struct Column {
        int16_t mFloor = NO_FLOOR;
        int16_t mDepth = 0;
        bool mConnected = false;
    };

    using Footprint = std::array<std::array<Column, SIDE>, SIDE>;
}

bool IceCrevasseFeature::place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random) {
    const int16_t origin = findFloor(blocks, x, y, z);
    if (origin == NO_FLOOR)
        return false;

    const float angle = FeatureRandom::nextFloat(random) * (2.0f * std::numbers::pi_v<float>);
    const float alongX = std::cos(angle);
    const float alongZ = std::sin(angle);
    const float curve = (FeatureRandom::nextFloat(random) * 2.0f - 1.0f) * TWIST;
    const int32_t carveDepth = FeatureRandom::between(random, 6, 11);
    const int32_t waterline = origin - FeatureRandom::between(random, 4, 7);
    Footprint footprint{};
    for (int32_t dx = -RADIUS; dx <= RADIUS; ++dx) {
        for (int32_t dz = -RADIUS; dz <= RADIUS; ++dz) {
            const float length = (dx * alongX + dz * alongZ) / HALF_LENGTH;
            if (std::abs(length) >= 1.0f)
                continue;

            const float width = HALF_WIDTH - std::abs(length);
            const float side = dz * alongX - dx * alongZ - curve * length * length;
            if (std::abs(side) >= width)
                continue;

            Column &column = footprint[dx + RADIUS][dz + RADIUS];
            column.mFloor = findFloor(blocks, x + dx, origin, z + dz);
            const float taper = std::max(std::abs(length), std::abs(side) / width);
            column.mDepth = static_cast<int16_t>(carveDepth - static_cast<int32_t>((carveDepth - 4) * taper));
        }
    }

    // disconnected floor patches may belong to another passage behind a wall
    std::array<int32_t, SIDE * SIDE> connected;
    connected[0] = RADIUS * SIDE + RADIUS;
    footprint[RADIUS][RADIUS].mConnected = true;
    size_t count = 1;
    for (size_t i = 0; i < count; ++i) {
        const int32_t ix = connected[i] / SIDE;
        const int32_t iz = connected[i] % SIDE;
        const Column &column = footprint[ix][iz];
        for (const auto &step: DecorationSupport::HORIZONTAL_PLANE) {
            const int32_t nx = ix + step.mX;
            const int32_t nz = iz + step.mZ;
            if (nx < 0 || nx >= SIDE || nz < 0 || nz >= SIDE)
                continue;

            Column &next = footprint[nx][nz];
            if (next.mConnected || next.mFloor == NO_FLOOR || std::abs(next.mFloor - column.mFloor) > 1)
                continue;

            next.mConnected = true;
            connected[count++] = nx * SIDE + nz;
        }
    }
    if (count < MIN_FOOTPRINT)
        return false;

    static const BlockState ice = VanillaBlocks::BRITTLE_ICE().toBlockState();
    for (size_t i = 0; i < count; ++i) {
        const int32_t ix = connected[i] / SIDE;
        const int32_t iz = connected[i] % SIDE;
        const Column &column = footprint[ix][iz];
        const int32_t worldX = x + ix - RADIUS;
        const int32_t worldZ = z + iz - RADIUS;
        const int32_t bottom = std::max(LevelChunk::MIN_Y + 1, origin - column.mDepth);
        blocks.setBlockStateAt(worldX, column.mFloor, worldZ, ice);
        for (int32_t blockY = column.mFloor - 1; blockY >= bottom; --blockY) {
            if (!canCarve(blocks.getBlockAt(worldX, blockY, worldZ)))
                break;

            blocks.setBlockStateAt(worldX, blockY, worldZ, blockY <= waterline ? DecorationSupport::waterState()
                                                                              : DecorationSupport::airState());
        }
    }
    return true;
}

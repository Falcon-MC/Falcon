#include "World/Level/DrySpawn.h"

#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockPathTraits.h"
#include "World/Level/Level.h"

#include <cstdlib>

namespace {
    constexpr int32_t SEARCH_RADIUS = 48;
    constexpr int32_t SEARCH_STEP = 4;

    bool isLiquid(const BlockState &state) {
        return (BlockMaterial::flagsOf(state) & BlockMaterial::FLAG_LIQUID) != 0;
    }

    bool isUnsafe(const BlockState &state) {
        constexpr uint32_t UNSAFE = BlockPathTraits::HARMFUL | BlockPathTraits::POWDER_SNOW | BlockPathTraits::PORTAL;
        return isLiquid(state) || (BlockPathTraits::of(state) & UNSAFE) != 0;
    }
}

bool DrySpawn::_isDryGround(Level &level, const Vector3i &place) {
    if (!level.isStandable(place.x, place.y, place.z))
        return false;

    for (int32_t y = place.y - 1; y <= place.y + 1; ++y) {
        if (isUnsafe(level.getBlockState(place.x, y, place.z)))
            return false;
    }
    return true;
}

std::optional<Vector3i> DrySpawn::findAround(Level &level, int32_t x, int32_t z) {
    for (int32_t radius = 0; radius <= SEARCH_RADIUS; radius += SEARCH_STEP) {
        for (int32_t dx = -radius; dx <= radius; dx += SEARCH_STEP) {
            for (int32_t dz = -radius; dz <= radius; dz += SEARCH_STEP) {
                if (std::abs(dx) != radius && std::abs(dz) != radius)
                    continue;

                // the search for the ground answers nothing for a chunk that is not loaded
                level.getChunk((x + dx) >> 4, (z + dz) >> 4);
                const Vector3i place(x + dx, level.getAboveTopSolidBlock(x + dx, level.getMaxY(), z + dz), z + dz);
                if (_isDryGround(level, place))
                    return place;
            }
        }
    }
    return std::nullopt;
}

Vector3i DrySpawn::settle(Level &level, const Vector3i &spawn) {
    if (!isLiquid(level.getBlockState(spawn.x, spawn.y - 1, spawn.z)))
        return spawn;

    if (mSpawn != spawn || (mGround && !_isDryGround(level, *mGround))) {
        mSpawn = spawn;
        mGround = findAround(level, spawn.x, spawn.z);
    }
    return mGround.value_or(spawn);
}

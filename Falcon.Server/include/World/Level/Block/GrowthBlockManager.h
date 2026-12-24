#pragma once

#include "Core/Math/Vector3i.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"

#include <cstdint>
#include <optional>
#include <vector>

// remembers each block a growing plant changes, to hand them together to the growth events
class GrowthBlockManager : public BlockManager {
public:
    explicit GrowthBlockManager(Level &level) : BlockManager(level) {}

    void setBlockStateAt(int32_t x, int32_t y, int32_t z, const BlockState &state) override {
        if (!isCached(x, y, z))
            mChanged.emplace_back(x, y, z);
        BlockManager::setBlockStateAt(x, y, z, state);
    }

    void populateBeeNest(int32_t x, int32_t y, int32_t z, int32_t count) override {
        mNest = Vector3i(x, y, z);
        mBeeCount = count;
    }

    void applyBeeNest() {
        if (mNest && getLevel().getBlockState(mNest->x, mNest->y, mNest->z).mName == "minecraft:bee_nest")
            BlockManager::populateBeeNest(mNest->x, mNest->y, mNest->z, mBeeCount);
    }

    const std::vector<Vector3i> &getChanged() const {
        return mChanged;
    }

private:
    std::vector<Vector3i> mChanged;
    std::optional<Vector3i> mNest;
    int32_t mBeeCount = 0;
};

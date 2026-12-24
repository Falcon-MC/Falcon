#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <vector>

class Actor;
class BlockState;
class Level;
class ServerPlayer;
class ShownBlocks;
struct LiquidInfo;

// the blocks an actor moves among: the level's, or for a player what its client shows in their place.
// points at both: made for one call, never kept
class BlockView {
public:
    // implicit: a mob or a projectile hands over its level
    BlockView(Level &level) : mLevel(&level) {}

    BlockView(Level &level, const ServerPlayer &viewer);

    Level &getLevel() const {
        return *mLevel;
    }

    // null when the viewer shows nothing but the level's blocks
    const ShownBlocks *getShownBlocks() const {
        return mShown;
    }

    // as Level::peekBlockPtr: null when unloaded
    const BlockState *peekBlockPtr(int32_t x, int32_t y, int32_t z, int layer = 0) const;

    std::vector<AxisAlignedBB> getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor = nullptr) const;

    void getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor, std::vector<AxisAlignedBB> &out) const;

    LiquidInfo getLiquidInfo(int32_t x, int32_t y, int32_t z) const;

    Vector3f getLiquidFlowVector(const Vector3i &position) const;

private:
    Level *mLevel;
    const ShownBlocks *mShown = nullptr;
};

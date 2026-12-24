#include "World/Actor/AI/Navigation/PathTerrain.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/DoorOrientationBlock.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
    const float BLOCK_CENTER = 0.5f;
    const float MIN_WAY_SQUARED = 1.0e-6f;
    const float FULL_BLOCK = 0.9999999f;
    // the first blocks of a straight walk are looked at with a wider body
    const int32_t START_EXTRA_WIDTH = 2;

    int32_t floored(float value) {
        return (int32_t) std::floor(value);
    }

    bool isDoor(const BlockState &state) {
        return dynamic_cast<const DoorOrientationBlock *>(VanillaBlocks::fromState(state)) != nullptr;
    }

    // one axis of a straight line, moved on from block to block
    struct Axis {
        int32_t mBlock;
        int32_t mEnd;
        int32_t mStep;
        float mNext;
        float mSpan;

        Axis(float from, float to, float direction)
                : mBlock(floored(from)), mEnd(floored(to)), mStep(direction >= 0.0f ? 1 : -1),
                  mNext(std::numeric_limits<float>::infinity()), mSpan(std::numeric_limits<float>::infinity()) {
            if (direction == 0.0f)
                return;
            const float border = direction > 0.0f ? (float) mBlock + 1.0f : (float) mBlock;
            mNext = (border - from) / direction;
            mSpan = std::fabs(1.0f / direction);
        }

        bool isReached() const {
            return (mEnd - mBlock) * mStep <= 0;
        }

        void advance() {
            mBlock += mStep;
            mNext += mSpan;
        }
    };

    bool canStandOver(Level &level, const MobActor &mob, const BlockState &state, PathTerrain::Ground ground) {
        if (state.mName == BlockNames::AIR)
            return ground == PathTerrain::Ground::NotLiquid;
        if (isDoor(state) || LiquidView(state).isLava())
            return false;
        if (state.mName == BlockNames::MAGMA && !mob.isFireImmune())
            return false;
        // over water only while in it
        return !LiquidView(state).isWater() || PathTerrain::isWater(level, PathTerrain::blockAt(mob.getPosition()));
    }

    // the blocks the body fills there, only those ahead of `from`: what is behind the mob does not stop it
    bool isBodyFree(Level &level, const MobActor &mob, const Vector3i &feet, const PathTerrain::Walk &walk,
                    const Vector3f &from, float directionX, float directionZ) {
        const int32_t minX = feet.x - walk.mWidth / 2;
        const int32_t minZ = feet.z - walk.mWidth / 2;
        for (int32_t x = minX; x < minX + walk.mWidth; ++x) {
            for (int32_t z = minZ; z < minZ + walk.mWidth; ++z) {
                if (((float) x + BLOCK_CENTER - from.x) * directionX + ((float) z + BLOCK_CENTER - from.z) * directionZ
                    < 0.0f)
                    continue;

                for (int32_t y = feet.y; y < feet.y + walk.mHeight; ++y) {
                    const BlockState *state = level.peekBlockPtr(x, y, z);
                    if (state == nullptr || BlockShape::hasCollision(*state, &mob)
                        || (LiquidView(*state).isLava() && !mob.isFireImmune()))
                        return false;
                }

                if (walk.mGround == PathTerrain::Ground::Any)
                    continue;
                const BlockState *below = level.peekBlockPtr(x, feet.y - 1, z);
                if (below == nullptr || !canStandOver(level, mob, *below, walk.mGround))
                    return false;
            }
        }
        return true;
    }
}

Vector3i PathTerrain::blockAt(const Vector3f &position) {
    return Vector3i(floored(position.x), floored(position.y), floored(position.z));
}

Vector3i PathTerrain::blockOfPoint(const Vector3f &point, float width) {
    const float middle = std::floor(width + 1.0f) * 0.5f;
    return blockAt(Vector3f(point.x - middle, point.y, point.z - middle));
}

bool PathTerrain::isFootprintAir(Level &level, const Vector3f &position, float width) {
    const float half = width * 0.5f;
    const int32_t y = floored(position.y);
    for (int32_t x = floored(position.x - half); x <= floored(position.x + half); ++x) {
        for (int32_t z = floored(position.z - half); z <= floored(position.z + half); ++z) {
            const BlockState *state = level.peekBlockPtr(x, y, z);
            if (state == nullptr || state->mName != BlockNames::AIR)
                return false;
        }
    }
    return true;
}

float PathTerrain::groundUnder(Level &level, const MobActor &mob, const Vector3f &position) {
    const float half = mob.getSize().mWidth * 0.5f;
    const int32_t y = floored(position.y);
    float top = position.y;
    for (int32_t x = floored(position.x - half); x <= floored(position.x + half); ++x) {
        for (int32_t z = floored(position.z - half); z <= floored(position.z + half); ++z) {
            const BlockState *state = level.peekBlockPtr(x, y, z);
            // the game leaves out the doors and that one kind of chest
            if (state == nullptr || state->mName == BlockNames::CHEST || isDoor(*state))
                continue;

            if (state->mName == BlockNames::WATER && LiquidView(*state).isSource())
                top = std::max(top, (float) y + 1.0f);
            if (const std::optional<float> block = topOf(level, mob, Vector3i(x, y, z)))
                top = std::max(top, *block);
        }
    }
    return top;
}

std::optional<float> PathTerrain::topOf(Level &level, const MobActor &mob, const Vector3i &block) {
    const BlockState *state = level.peekBlockPtr(block.x, block.y, block.z);
    if (state == nullptr)
        return std::nullopt;

    const AxisAlignedBB shape = BlockShape::getShapeAt(*state, block.x, block.y, block.z, &mob);
    return shape.isEmpty() ? std::nullopt : std::optional<float>(shape.mMaxY);
}

std::optional<float> PathTerrain::lowTopOf(Level &level, const MobActor &mob, const Vector3i &block) {
    const BlockState *state = level.peekBlockPtr(block.x, block.y, block.z);
    if (state == nullptr)
        return std::nullopt;

    const AxisAlignedBB shape = BlockShape::getShapeAt(*state, block.x, block.y, block.z, &mob);
    if (shape.isEmpty() || shape.mMaxY - shape.mMinY >= FULL_BLOCK || shape.mMaxY - (float) block.y >= FULL_BLOCK)
        return std::nullopt;
    return shape.mMaxY;
}

bool PathTerrain::isWater(Level &level, const Vector3i &block) {
    const LiquidInfo info = level.getLiquidInfo(block.x, block.y, block.z);
    return info.water || info.bubble;
}

bool PathTerrain::isWaterWay(Level &level, const Vector3f &from, const Vector3f &to) {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float dz = to.z - from.z;
    if (dx * dx + dy * dy + dz * dz < MIN_WAY_SQUARED)
        return false;

    Axis x(from.x, to.x, dx);
    Axis y(from.y, to.y, dy);
    Axis z(from.z, to.z, dz);
    while (!x.isReached() || !y.isReached() || !z.isReached()) {
        if (x.mNext < y.mNext && x.mNext < z.mNext)
            x.advance();
        else if (y.mNext < z.mNext)
            y.advance();
        else
            z.advance();
        if (!isWater(level, Vector3i(x.mBlock, y.mBlock, z.mBlock)))
            return false;
    }
    return true;
}

bool PathTerrain::isWalkWay(Level &level, const MobActor &mob, const Vector3f &from, const Vector3f &to,
                            const Walk &walk) {
    const float dx = to.x - from.x;
    const float dz = to.z - from.z;
    if (dx * dx + dz * dz < MIN_WAY_SQUARED)
        return false;

    Axis x(from.x, to.x, dx);
    Axis z(from.z, to.z, dz);
    const int32_t y = floored(from.y);
    const Walk start{walk.mWidth + START_EXTRA_WIDTH, walk.mHeight, walk.mGround};
    if (!isBodyFree(level, mob, Vector3i(x.mBlock, y, z.mBlock), start, from, dx, dz))
        return false;

    while (!x.isReached() || !z.isReached()) {
        if (x.mNext < z.mNext)
            x.advance();
        else
            z.advance();
        if (!isBodyFree(level, mob, Vector3i(x.mBlock, y, z.mBlock), walk, from, dx, dz))
            return false;
    }
    return true;
}

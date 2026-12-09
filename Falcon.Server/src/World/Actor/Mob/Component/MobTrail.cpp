#include "World/Actor/Mob/Component/MobTrail.h"

#include "Core/Math/MathConstants.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/BlockStateUpgrades.h"

#include <cmath>
#include <cstdlib>

namespace {
    using MathConstants::DEGREES_TO_RADIANS_F;
    using Trail = EntityDefinitions::Trail;

    const char *const GRIEFING_RULE = "mobgriefing";
    // corners without an extent: a quarter block around the feet
    const float CORNER_SPREAD = 0.25f;

    Vector3i floored(float x, float y, float z) {
        return Vector3i((int32_t) std::floor(x), (int32_t) std::floor(y), (int32_t) std::floor(z));
    }

    // the offset turns with the axis the mob faces most: x to its right, z ahead
    void turnedOffset(const Vector3f &offset, const Vector3f &rotation, float &dx, float &dz) {
        const float pitch = rotation.x * DEGREES_TO_RADIANS_F;
        const float yaw = rotation.y * DEGREES_TO_RADIANS_F;
        const float facingX = -std::cos(pitch) * std::sin(yaw);
        const float facingZ = std::cos(pitch) * std::cos(yaw);
        if (std::fabs(facingX) <= std::fabs(facingZ)) {
            dx = facingZ <= 0.0f ? offset.x : -offset.x;
            dz = facingZ <= 0.0f ? -offset.z : offset.z;
            return;
        }
        dx = facingX <= 0.0f ? -offset.z : offset.z;
        dz = facingX <= 0.0f ? -offset.x : offset.x;
    }

    bool resolveBlock(const std::string &identifier, BlockState &out) {
        const std::string name = BlockStateUpgrades::currentName(identifier);
        const Tag *defaults = BlockPaletteRegistry::getInstance().getDefaultStates(name);
        if (defaults == nullptr)
            return false;
        out = BlockState(name, *defaults);
        return true;
    }

    // every condition holds at its height above the position; a block not loaded is unknown and fails
    bool meetsConditions(Level &level, const Trail &trail, const Vector3i &position) {
        for (const Trail::Condition &condition: trail.mConditions) {
            const BlockState *block = level.peekBlockPtr(position.x, position.y + condition.mYOffset, position.z);
            if (block == nullptr)
                return false;
            bool matched = false;
            for (const BlockPlacementFilter::Match &match: condition.mBlocks) {
                if (BlockPlacementFilter::matches(match, *block)) {
                    matched = true;
                    break;
                }
            }
            if (!matched)
                return false;
        }
        return true;
    }

    // block: the placed block's own rule, as an item placing it; standard: also the actors in the way
    bool passesChecks(ServerNetworkHandler &owner, Level &level, const MobActor &mob, const Trail &trail,
                      const Vector3i &position, const BlockState &state) {
        if (trail.mChecks == Trail::Checks::None)
            return true;
        const BlockState *existing = level.peekBlockPtr(position.x, position.y, position.z);
        if (existing == nullptr || !BlockSupport::isReplaceable(*existing))
            return false;
        const Block *block = VanillaBlocks::fromIdentifier(state.mName);
        if (block != nullptr && !block->canPlaceAt(level, position, PlacementOrientation::FACE_UP))
            return false;
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state.mName);
        if (custom != nullptr && !custom->mPlacementFilter.allowsPlacement(level, position,
                                                                           PlacementOrientation::FACE_UP))
            return false;
        return trail.mChecks != Trail::Checks::Standard
               || !BlockActionHandler::isBlockedByActor(owner, level, position, state, mob);
    }
}

// the game compares the block of the feet with the one before the move, and counts a landing as a change
void MobTrail::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const Vector3f position = mob.getPosition();
    const Vector3i block = floored(position.x, position.y, position.z);
    const bool moved = mStarted && block != mLastBlock;
    const bool landed = mob.isOnGround() && !mWasOnGround;
    mStarted = true;
    mLastBlock = block;
    mWasOnGround = mob.isOnGround();

    const auto *trail = mob._fields<std::shared_ptr<const Trail>>(EntityDefinitions::ComponentId::Trail);
    if (trail == nullptr || *trail == nullptr || !mob.isAlive())
        return;
    if ((*trail)->mOnlyOnBlockChange && !moved && !landed)
        return;
    _place(owner, mob, **trail);
}

void MobTrail::_place(ServerNetworkHandler &owner, MobActor &mob, const Trail &trail) {
    Level &level = owner.getLevelFor(mob);
    if (!level.getGameRules().getBool(GRIEFING_RULE))
        return;

    BlockState state;
    if (!resolveBlock(trail.mBlock, state))
        return;
    // a solid block on the mob itself would shut it in: the game refuses it without an offset
    const BlockData *data = BlockDataTable::find(state.mName.c_str());
    const bool noOffset = trail.mOffset.x == 0.0f && trail.mOffset.y == 0.0f && trail.mOffset.z == 0.0f;
    if (noOffset && data != nullptr && data->mSolid)
        return;
    if (trail.mFilter != nullptr && !EntityFilter::test(*trail.mFilter, owner, mob, mob.getTarget(owner)))
        return;

    std::vector<Vector3i> placed;
    for (const Vector3i &position: positionsOf(trail, mob.getPosition(), mob.getRotation())) {
        if (position.y < level.getMinY() || position.y > level.getMaxY())
            continue;
        if (!meetsConditions(level, trail, position) || !passesChecks(owner, level, mob, trail, position, state))
            continue;
        level.setBlock(position, state, false);
        placed.push_back(position);
    }
    // the neighbours hear of the shape once it stands whole: frosted ice melts beside fewer than two of its kind
    for (const Vector3i &position: placed)
        level.onBlockPlaced(position, state);
}

std::vector<Vector3i> MobTrail::positionsOf(const Trail &trail, const Vector3f &position, const Vector3f &rotation) {
    float dx = 0.0f;
    float dz = 0.0f;
    turnedOffset(trail.mOffset, rotation, dx, dz);
    std::vector<Vector3i> positions;

    if (trail.mShape == Trail::Shape::Corners) {
        // each corner is floored to its block before the offset moves it
        const float spread = trail.mExtent != 0 ? (float) trail.mExtent : CORNER_SPREAD;
        const float y = std::floor(position.y) + trail.mOffset.y;
        positions.reserve(4);
        for (int32_t corner = 0; corner < 4; corner++) {
            const float signX = (corner & 1) != 0 ? 1.0f : -1.0f;
            const float signZ = (corner & 2) != 0 ? 1.0f : -1.0f;
            positions.push_back(floored(std::floor(position.x + signX * spread) + dx, y,
                                        std::floor(position.z + signZ * spread) + dz));
        }
        return positions;
    }

    const float centerX = position.x + dx;
    const float centerZ = position.z + dz;
    const Vector3i center = floored(centerX, position.y + trail.mOffset.y, centerZ);
    const int32_t extent = std::abs(trail.mExtent);
    const float radiusSquared = (float) (trail.mExtent * trail.mExtent);
    positions.reserve((size_t) (2 * extent + 1) * (size_t) (2 * extent + 1));
    for (int32_t x = center.x - extent; x <= center.x + extent; x++) {
        for (int32_t z = center.z - extent; z <= center.z + extent; z++) {
            const float fromX = (float) x + 0.5f - centerX;
            const float fromZ = (float) z + 0.5f - centerZ;
            // the circle keeps the blocks strictly inside, measured from the unfloored center
            if (trail.mShape == Trail::Shape::Circle && radiusSquared <= fromX * fromX + fromZ * fromZ)
                continue;
            positions.emplace_back(x, center.y, z);
        }
    }
    return positions;
}

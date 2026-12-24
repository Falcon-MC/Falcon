#include "World/Actor/AI/Navigation/WalkFollower.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "World/Actor/AI/Navigation/PathTerrain.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/CauldronBlock.h"
#include "World/Level/Block/ComposterBlock.h"
#include "World/Level/Block/DoorBlock.h"
#include "World/Level/Block/DoorOrientationBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Math/VectorMath.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
    using VectorMath::distanceSquared;

    const float MIN_REACH = 0.6f;
    const float SWIM_REACH_SQUARED = 0.36f;
    const float AMPHIBIOUS_REACH_SQUARED = 0.64f;
    const int32_t MAX_FLOAT_DEPTH = 16;
    // a straight walk tests a body one half wider than the mob's, of two blocks at least
    const int32_t MIN_WAY_WIDTH = 2;
    // a climber stops within its width scaled by the square root of that
    const float CLIMB_REACH_FACTOR = 0.75f;
    const float DOOR_PANEL_LIMIT = 0.5f;
    const char *const AMPHIBIOUS_MOVEMENT = "minecraft:movement.amphibious";

    // the sides of a block, in the order a door's direction counts them
    enum Side : int32_t { North = 0, East = 1, South = 2, West = 3 };

    int32_t sideOf(const AxisAlignedBB &panel, const Vector3i &block) {
        if (panel.mMaxX - panel.mMinX < DOOR_PANEL_LIMIT)
            return panel.mMinX - (float) block.x < DOOR_PANEL_LIMIT ? West : East;
        return panel.mMinZ - (float) block.z < DOOR_PANEL_LIMIT ? North : South;
    }

    int32_t sideTowards(const Vector3f &from, const Vector3f &to) {
        const float dx = to.x - from.x;
        const float dz = to.z - from.z;
        if (std::fabs(dx) > std::fabs(dz))
            return dx > 0.0f ? East : West;
        return dz > 0.0f ? South : North;
    }

    // over the liquid the mob is in, at most that many blocks up
    float surfaceOver(Level &level, const Vector3f &feet, bool lava) {
        const Vector3i block = PathTerrain::blockAt(feet);
        for (int32_t offset = 0; offset <= MAX_FLOAT_DEPTH; ++offset) {
            const LiquidInfo liquid = level.getLiquidInfo(block.x, block.y + offset, block.z);
            if (lava ? !liquid.lava : !liquid.water && !liquid.bubble)
                return (float) (block.y + offset);
        }
        return (float) block.y;
    }
}

Vector3f WalkFollower::position(Step &step) const {
    const Vector3f &feet = step.mMob.getPosition();
    if (step.mOptions.mCanFloat && step.isInWater())
        return Vector3f(feet.x, surfaceOver(step.mLevel, feet, false), feet.z);
    // a strider keeps its feet in the lava its path lies on
    if (step.mOptions.floatsOnLava())
        return Vector3f(feet.x, surfaceOver(step.mLevel, feet, true), feet.z);
    return Vector3f(feet.x, std::floor(feet.y), feet.z);
}

bool WalkFollower::canUpdate(Step &step) const {
    if (step.mMob.isOnGround() || _flies(step))
        return true;
    if (step.mMob.isRiding()) {
        const Actor *vehicle = RideSystem::resolve(step.mOwner, step.mMob.getVehicleId());
        if (vehicle != nullptr && vehicle->isOnGround())
            return true;
    }
    return step.isInLiquid();
}

bool WalkFollower::update(Step &step, const Vector3f &position) const {
    const float reach = std::max(step.mMob.getSize().mWidth * 0.5f, MIN_REACH);
    const size_t end = _flies(step) ? _endOfType(step.mPath) : _endOfHeight(step.mPath, position.y);
    return _advance(step, position, reach * reach, end);
}

std::optional<Vector3f> WalkFollower::aim(Step &step) const {
    Level &level = step.mLevel;
    const MobActor &mob = step.mMob;
    const Vector3f point = step.mPath.current();
    Vector3f target = point;
    if (!_flies(step) && PathTerrain::isFootprintAir(level, target, mob.getSize().mWidth))
        target.y -= 1.0f;
    target.y = PathTerrain::groundUnder(level, mob, target);

    const Vector3i feet = PathTerrain::blockAt(mob.getPosition());
    if (const BlockState *inside = level.peekBlockPtr(feet.x, feet.y, feet.z)) {
        const Block *block = VanillaBlocks::fromState(*inside);
        // out of a hollow block: over its rim
        if (dynamic_cast<const CauldronBlock *>(block) != nullptr
            || dynamic_cast<const ComposterBlock *>(block) != nullptr) {
            if (const std::optional<float> rim = PathTerrain::topOf(level, mob, feet))
                target.y = *rim;
        }
        if (block != nullptr && block->getTraversal() == BlockTraversal::PowderSnow && mob.canStandOnPowderSnow()
            && point.y > (float) feet.y)
            target.y += 1.0f;
    }

    const Vector3i block = PathTerrain::blockAt(point);
    if (const std::optional<float> top = PathTerrain::lowTopOf(level, mob, block))
        target.y = *top;
    // a fence under the point stands higher than its block
    const std::optional<float> below = PathTerrain::topOf(level, mob, Vector3i(block.x, block.y - 1, block.z));
    if (below.has_value() && *below > target.y)
        target.y = *below;
    return target;
}

bool WalkFollower::_advance(Step &step, const Vector3f &position, float radiusSquared, size_t end) {
    Path &path = step.mPath;
    const PathNodeType type = path.getType(path.getIndex());
    for (size_t index = path.getIndex(); index < end; ++index) {
        if (_isHeldByDoor(step, index))
            return true;
        const bool endsHere = index + 1 == path.size() && step.mEndRadius > 0.0f;
        if (distanceSquared(path.at(index), position)
            < (endsHere ? step.mEndRadius * step.mEndRadius : radiusSquared))
            path.setIndex(index + 1);
    }

    // on the ground a mob keeps to its points: only swimmers and fliers cut
    if (type != PathNodeType::Water && type != PathNodeType::Air)
        return false;
    for (size_t index = end; index > path.getIndex();) {
        --index;
        if (_isWayClear(step, position, path.at(index))) {
            path.setIndex(index);
            break;
        }
    }
    return false;
}

size_t WalkFollower::_endOfType(const Path &path) {
    const size_t index = path.getIndex();
    for (size_t next = index + 1; next < path.size(); ++next) {
        if (path.getType(next) != path.getType(index))
            return next - 1;
    }
    return path.size();
}

bool WalkFollower::_flies(const Step &step) {
    return step.mOptions.mCanFly;
}

// a door the mob opens or breaks, whose panel stands between that point and the next
bool WalkFollower::_isHeldByDoor(Step &step, size_t index) {
    const PathOptions &options = step.mOptions;
    const Path &path = step.mPath;
    if ((!options.mOpensDoors && !options.mBreaksDoors) || index + 1 >= path.size())
        return false;

    MobActor &mob = step.mMob;
    Level &level = step.mLevel;
    const Vector3i block = PathTerrain::blockOfPoint(path.at(index), mob.getSize().mWidth);
    const BlockState *state = level.peekBlockPtr(block.x, block.y, block.z);
    if (state == nullptr || dynamic_cast<const DoorOrientationBlock *>(VanillaBlocks::fromState(*state)) == nullptr
        || !DoorBlock::isOpenableByHand(state->mName))
        return false;
    if (!options.mOpensDoors
        && (step.mOwner.getProperties().getDifficulty() != Difficulty::Hard
            || !level.getGameRules().getBool("mobgriefing")))
        return false;

    std::vector<AxisAlignedBB> panels;
    BlockShape::appendShapesAt(*state, block.x, block.y, block.z, &mob,
                               [&level](int32_t x, int32_t y, int32_t z) { return level.peekBlockPtr(x, y, z); },
                               panels);
    if (panels.empty())
        return false;

    const int32_t panel = sideOf(panels.front(), block);
    const int32_t way = sideTowards(path.at(index), path.at(index + 1));
    if (panel == way)
        return true;
    if (((panel + 2) & 3) != way)
        return false;
    // the panel is where the mob comes in: behind it once it stands in the door's block
    const AxisAlignedBB cell((float) block.x, (float) block.y, (float) block.z, (float) block.x + 1.0f,
                             (float) block.y + 1.0f, (float) block.z + 1.0f);
    return !cell.intersectsWith(ActorPushSystem::boundingBoxOf(mob), 0.0f);
}

bool WalkFollower::_isWayClear(Step &step, const Vector3f &from, const Vector3f &to) {
    const MobActor &mob = step.mMob;
    if (step.mOptions.mCanSwim && PathTerrain::isWater(step.mLevel, PathTerrain::blockAt(from)))
        return PathTerrain::isWater(step.mLevel, PathTerrain::blockAt(to))
               && PathTerrain::isWaterWay(step.mLevel, from, to);
    if (step.mOptions.mHasPreferredPath || !step.mOptions.mCanWalk)
        return false;

    const ActorSize size = mob.getSize();
    const int32_t width = std::max(MIN_WAY_WIDTH, (int32_t) std::ceil(size.mWidth));
    const PathTerrain::Walk walk{width + width / 2, (int32_t) std::floor(size.mHeight) + 1,
                                 _flies(step) ? PathTerrain::Ground::Any : PathTerrain::Ground::Solid};
    return PathTerrain::isWalkWay(step.mLevel, mob, from, to, walk);
}

bool ClimbFollower::canUpdate(Step &step) const {
    return step.mMob.hasHorizontalCollision() || WalkFollower::canUpdate(step);
}

std::optional<Vector3f> ClimbFollower::aimWithoutPath(Step &step) const {
    if (!step.mDestination.has_value())
        return std::nullopt;

    const MobActor &mob = step.mMob;
    const ActorSize size = mob.getSize();
    const Vector3f &position = mob.getPosition();
    const Vector3i destination = *step.mDestination;
    const float reach = size.mWidth * size.mWidth * CLIMB_REACH_FACTOR;
    // over the destination: its column is enough, the mob falls on it
    const Vector3i column(destination.x, (int32_t) std::floor(position.y), destination.z);
    const bool over = position.y > (float) destination.y
                      && distanceSquared(VectorMath::centerOf(column), position) < reach;
    const Vector3f corner((float) destination.x, (float) destination.y, (float) destination.z);
    const PathTerrain::Walk walk{(int32_t) std::ceil(size.mWidth), 2 * (int32_t) std::ceil(size.mHeight),
                                 PathTerrain::Ground::NotLiquid};
    if (over || distanceSquared(VectorMath::centerOf(destination), position) < reach
        || !PathTerrain::isWalkWay(step.mLevel, mob, position, corner, walk)) {
        step.mDestination.reset();
        return std::nullopt;
    }
    return VectorMath::bottomCenterOf(destination);
}

void ClimbFollower::prepare(Step &step) const {
    _setFlag(step, ActorFlag::WallClimbing, step.mDestination.has_value() && step.mMob.hasHorizontalCollision());
}

Vector3f GenericFollower::position(Step &step) const {
    return step.isInWater() ? step.mMob.getPosition() : WalkFollower::position(step);
}

bool GenericFollower::update(Step &step, const Vector3f &position) const {
    if (!step.isInWater())
        return WalkFollower::update(step, position);

    const Path &path = step.mPath;
    const PathNodeType type = path.getType(path.getIndex());
    const bool followsType = _flies(step) || type == PathNodeType::Water || type == PathNodeType::Breach;
    const bool amphibious = step.mMob.getComponent(AMPHIBIOUS_MOVEMENT) != nullptr;
    return _advance(step, position, amphibious ? AMPHIBIOUS_REACH_SQUARED : SWIM_REACH_SQUARED,
                    followsType ? _endOfType(path) : _endOfHeight(path, position.y));
}

std::optional<Vector3f> GenericFollower::aim(Step &step) const {
    if (!step.isInWater())
        return WalkFollower::aim(step);

    Level &level = step.mLevel;
    const MobActor &mob = step.mMob;
    Path &path = step.mPath;
    Vector3f target = path.current();
    const Vector3i block = PathTerrain::blockAt(target);
    const PathNodeType type = path.getType(path.getIndex());
    if (type == PathNodeType::Breach) {
        _setFlag(step, ActorFlag::Sprinting, true);
        step.mMob.getMoveControl().requestBreach();
        path.advance();
    } else if (type == PathNodeType::Water) {
        if (!mob.isOnGround() && PathTerrain::blockAt(mob.getPosition()) == block)
            path.advance();
        _setFlag(step, ActorFlag::Swimming, true);
    } else {
        _setFlag(step, ActorFlag::Swimming, false);
        // the game measures the footprint from the low corner of the point's block
        Vector3f corner((float) block.x, (float) block.y, (float) block.z);
        if (!_flies(step) && !PathTerrain::isFootprintAir(level, corner, mob.getSize().mWidth))
            corner.y -= 1.0f;
        target.y = PathTerrain::groundUnder(level, mob, corner);
    }

    if (const std::optional<float> top = PathTerrain::lowTopOf(level, mob, PathTerrain::blockAt(target)))
        target.y += *top - std::floor(*top);
    return target;
}

void GenericFollower::prepare(Step &step) const {
    // a stopped navigation has no path left; one walked to its end keeps it
    if (step.mPath.isEmpty())
        _setFlag(step, ActorFlag::Swimming, false);
}

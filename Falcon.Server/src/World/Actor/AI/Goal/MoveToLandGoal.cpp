#include "World/Actor/AI/Goal/MoveToLandGoal.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathFinder.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>

namespace {
    // the walk aims this far past the land along the line from the mob, onto the land rather than at its edge
    const float OVERSHOOT = 2.0f;
    // the walk's path ends past the land: the game lets it end the overshoot and a block more past the goal radius,
    // where the goal radius alone would drop the walk at once
    const float PATH_END_SLACK = 1.0f;
    const float MIN_AIM_DISTANCE = 1.0e-4f;

    bool isInWater(ServerNetworkHandler &owner, const MobActor &mob) {
        return LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition()).water;
    }
}

MoveToLandGoal::MoveToLandGoal(Settings settings) : BaseMoveToBlockGoal(settings) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool MoveToLandGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return isInWater(owner, mob) && BaseMoveToBlockGoal::canUse(owner, mob);
}

bool MoveToLandGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return isInWater(owner, mob) && BaseMoveToBlockGoal::canContinueToUse(owner, mob);
}

// the game reads the materials: a solid one under air, so water, plants or snow over the block rule it out
bool MoveToLandGoal::isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) {
    Level &level = owner.getLevelFor(mob);
    const BlockState *ground = level.peekBlockPtr(position.x, position.y, position.z);
    if (ground == nullptr || (BlockMaterial::flagsOf(*ground) & BlockMaterial::FLAG_SOLID) == 0)
        return false;

    const BlockState *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    BlockMaterialType material;
    return above != nullptr && BlockMaterial::find(*above, material) && material == BlockMaterialType::Air;
}

// a path that reaches the block above, not one ending near it: land behind a wall is skipped; the game's bounds,
// its node budget and no node at the follow range from the target or farther
bool MoveToLandGoal::canReach(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) const {
    PathFinder::Limits limits;
    limits.mMaxExpansions = PathFinder::GAME_MAX_EXPANSIONS;
    limits.mMaxDistance = mob.getFollowRange();
    const Vector3f point((float) position.x, (float) position.y + getSettings().mTargetYOffset, (float) position.z);
    Path path;
    return PathFinder::get().findPath(owner.getLevelFor(mob), mob, mob.getSize(), point,
                                      mob.getNavigation().getOptions(), limits, path)
           && path.reachesTarget();
}

void MoveToLandGoal::moveToTarget(MobActor &mob) {
    const Vector3i &target = getTarget();
    Vector3f point((float) target.x + 0.5f, (float) target.y + 1.0f, (float) target.z + 0.5f);
    const Vector3f &position = mob.getPosition();
    const float dx = point.x - position.x;
    const float dy = point.y - position.y;
    const float dz = point.z - position.z;
    const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (length >= MIN_AIM_DISTANCE) {
        point.x += dx / length * OVERSHOOT;
        point.y += dy / length * OVERSHOOT;
        point.z += dz / length * OVERSHOOT;
    }
    mob.getNavigation().moveTo(point, getSettings().mSpeed);
}

float MoveToLandGoal::pathEndRadiusSquared() const {
    const float reach = std::fabs(getSettings().mGoalRadius) + OVERSHOOT + PATH_END_SLACK;
    return reach * reach;
}

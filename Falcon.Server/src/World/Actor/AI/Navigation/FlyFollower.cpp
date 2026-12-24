#include "World/Actor/AI/Navigation/FlyFollower.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "World/Actor/AI/Navigation/PathTerrain.h"
#include "World/Actor/Mob/MobActor.h"
#include "Core/Math/VectorMath.h"

#include <algorithm>
#include <cstddef>

namespace {
    using VectorMath::distanceSquared;

    const float FLY_REACH = 1.0f;
    const float HOVER_REACH = 0.8f;
    const float PASSING_REACH_SQUARED = 0.25f;
}

Vector3f FlyFollower::position(Step &step) const {
    return step.mMob.getPosition();
}

bool FlyFollower::canUpdate(Step &step) const {
    if (step.mMob.isRiding())
        return step.mOptions.mCanFloat && step.isInWater();
    return step.mOptions.mCanPathFromAir || step.mMob.isOnGround() || step.isInLiquid();
}

bool FlyFollower::update(Step &step, const Vector3f &position) const {
    Path &path = step.mPath;
    const float reach = std::max(step.mMob.getSize().mWidth, FLY_REACH);
    const size_t end = _endOfHeight(path, position.y);
    for (size_t index = path.getIndex(); index < end; ++index) {
        if (distanceSquared(path.at(index), position) < reach * reach)
            path.setIndex(index + 1);
    }
    return false;
}

void FlyFollower::drift(Step &step) const {
    const float reach = std::max(step.mMob.getSize().mWidth, FLY_REACH);
    if (distanceSquared(step.mPath.current(), step.mMob.getPosition()) <= reach * reach)
        step.mPath.advance();
}

std::optional<Vector3f> FlyFollower::aim(Step &step) const {
    return step.mPath.current();
}

bool FloatFollower::canUpdate(Step &step) const {
    (void) step;
    return false;
}

Vector3f HoverFollower::position(Step &step) const {
    const Vector3f &feet = step.mMob.getPosition();
    return Vector3f(feet.x, feet.y + step.mMob.getSize().mHeight * 0.5f, feet.z);
}

bool HoverFollower::update(Step &step, const Vector3f &position) const {
    Path &path = step.mPath;
    const float reach = std::max(step.mMob.getSize().mWidth, HOVER_REACH);
    // the point after the row counts too
    const size_t end = std::min(_endOfHeight(path, position.y) + 1, path.size());
    for (size_t index = path.getIndex(); index < end; ++index) {
        if (distanceSquared(path.at(index), position) < reach * reach)
            path.setIndex(index + 1);
    }
    return false;
}

// passing by the point is enough: the line of its motion counts, not where the mob is on it
void HoverFollower::drift(Step &step) const {
    const Vector3f middle = position(step);
    const Vector3f &motion = step.mMob.getMotion();
    const Vector3f &current = step.mPath.current();
    const Vector3f point(current.x, current.y + 0.5f, current.z);
    const float speedSquared = motion.x * motion.x + motion.y * motion.y + motion.z * motion.z;
    if (speedSquared == 0.0f)
        return;

    const float along = ((point.x - middle.x) * motion.x + (point.y - middle.y) * motion.y
                         + (point.z - middle.z) * motion.z)
                        / speedSquared;
    const Vector3f closest(middle.x + motion.x * along, middle.y + motion.y * along, middle.z + motion.z * along);
    if (distanceSquared(closest, point) < PASSING_REACH_SQUARED)
        step.mPath.advance();
}

std::optional<Vector3f> HoverFollower::aim(Step &step) const {
    return VectorMath::centerOf(
            PathTerrain::blockOfPoint(step.mPath.current(), step.mMob.getSize().mWidth));
}

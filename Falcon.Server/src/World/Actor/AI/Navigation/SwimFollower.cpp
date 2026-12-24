#include "World/Actor/AI/Navigation/SwimFollower.h"

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathTerrain.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockClip.h"
#include "Core/Math/VectorMath.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
    using VectorMath::distanceSquared;

    const size_t MAX_SKIPPED_POINTS = 6;
    const float MAX_CUT_SQUARED = 36.0f;
}

Vector3f SwimFollower::position(Step &step) const {
    const Vector3f &feet = step.mMob.getPosition();
    return Vector3f(feet.x, feet.y + step.mMob.getSize().mHeight * 0.5f, feet.z);
}

bool SwimFollower::canUpdate(Step &step) const {
    return step.isInLiquid();
}

bool SwimFollower::update(Step &step, const Vector3f &position) const {
    Path &path = step.mPath;
    const ActorSize size = step.mMob.getSize();
    if (distanceSquared(path.current(), position) < size.mWidth * size.mWidth)
        path.advance();

    for (size_t index = std::min(path.size() - 1, path.getIndex() + MAX_SKIPPED_POINTS); index > path.getIndex();
         --index) {
        const Vector3f &point = path.at(index);
        if (distanceSquared(point, position) > MAX_CUT_SQUARED)
            continue;

        BlockClipHit hit;
        if (!BlockClip::clip(step.mLevel, position, Vector3f(point.x, point.y + size.mHeight * 0.5f, point.z),
                             &step.mMob, hit)) {
            path.setIndex(index);
            break;
        }
    }
    return false;
}

std::optional<Vector3f> SwimFollower::aim(Step &step) const {
    const MobActor &mob = step.mMob;
    Path &path = step.mPath;
    const Vector3f middle = position(step);
    const Vector3f &reached = path.current();
    if (middle.y > reached.y && !mob.isOnGround() && std::floor(middle.x) == std::floor(reached.x)
        && std::floor(middle.z) == std::floor(reached.z))
        path.advance();
    if (path.isDone())
        return std::nullopt;

    // over the point: a swimmer reaches it from above
    const Vector3f &point = path.current();
    const Vector3f above(std::floor(point.x), std::floor(point.y + 1.0f), std::floor(point.z));
    return Vector3f(point.x, PathTerrain::groundUnder(step.mLevel, mob, above), point.z);
}

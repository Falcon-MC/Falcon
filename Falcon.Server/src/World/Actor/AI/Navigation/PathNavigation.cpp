#include "World/Actor/AI/Navigation/PathNavigation.h"

#include "World/Actor/AI/Navigation/PathFinder.h"
#include "World/Actor/AI/Navigation/PathTerrain.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Math/VectorMath.h"

#include <cstddef>
#include <utility>

namespace {
    // light the sky loses at dusk or in a thunderstorm: no sun to avoid from there on
    const int32_t NIGHT_DARKENING = 4;
    // feet a hair under a block's top still stand on it
    const float FEET_ROUNDING = 0.05f;

    bool isUnderTheSky(Level &level, int32_t x, int32_t y, int32_t z) {
        return y >= level.getHeightAt(x, z);
    }
}

void PathNavigation::moveTo(const Vector3f &target, float speed, float endRadius) {
    mTarget = target;
    mTargetSpeed = speed;
    mTargetEndRadius = endRadius;
    mTargetIsActor = false;
    mNeedsPath = true;
}

void PathNavigation::moveTo(const Actor &target, float speed) {
    Vector3f point = target.getPosition();
    if (mOptions.mCanFly) {
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(target);
        point.y = (box.mMinY + box.mMaxY) * 0.5f;
    }
    moveTo(point, speed);
    mTargetIsActor = true;
}

void PathNavigation::stop(MobActor &mob) {
    _stop(mob.getMoveControl());
}

void PathNavigation::_stop(MoveControl &moveControl) {
    mNeedsPath = false;
    mSuspendsGravity = false;
    mPath.clear();
    moveControl.stop();
}

void PathNavigation::tick(ServerNetworkHandler &owner, MobActor &mob) {
    _tick(owner, mob, mob.getMoveControl());
}

bool PathNavigation::_tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &moveControl) {
    ++mTick;
    if (mFollower == nullptr)
        mFollower = &PathFollower::of(mob);

    PathFollower::Step step{owner, owner.getLevelFor(mob), mob, mOptions, mPath, mDestination, std::nullopt, mEndRadius};
    const bool searched = !mNeedsPath || _search(step);
    mFollower->prepare(step);

    std::optional<Vector3f> target;
    if (mPath.isDone()) {
        target = mFollower->aimWithoutPath(step);
    } else {
        _follow(step, moveControl);
        if (!mPath.isDone())
            target = mFollower->aim(step);
    }
    mSuspendsGravity = mFollower->suspendsGravity() && !mPath.isDone();

    if (target.has_value())
        moveControl.setWantedPosition(*target, mSpeed);
    return searched;
}

bool PathNavigation::_search(PathFollower::Step &step) {
    MobActor &mob = step.mMob;
    // a climber sets off even without a path
    const bool keepsDestination = mFollower->keepsDestination();
    if (keepsDestination) {
        mDestination = PathTerrain::blockAt(mTarget);
        mSpeed = mTargetSpeed;
    }

    if (!mFollower->canUpdate(step)) {
        // the game refuses the request and its goals ask again: ours do not hear of it, a falling mob keeps it until
        // it lands
        mNeedsPath = !keepsDestination && mFollower->searchesOnGround() && mob.hasGravity() && !mob.isRiding();
        return true;
    }

    if (!PathFinder::tryReserveSearch(step.mOwner.getCurrentTick()))
        return false;

    mNeedsPath = false;
    Path path;
    if (mob.getFlags().get(ActorFlag::PlayingDead)
        || !PathFinder::get().findPath(step.mLevel, mob, mTarget, mOptions, path, mTargetIsActor))
        return true;

    // the same path again: the mob keeps its place on it
    if (mPath.isDone() || mPath.getWaypoints() != path.getWaypoints())
        mPath = std::move(path);
    if (mOptions.mAvoidSun)
        _keepOutOfTheSun(step);
    if (mPath.isEmpty())
        return true;

    mSpeed = mTargetSpeed;
    mEndRadius = mTargetEndRadius;
    step.mEndRadius = mEndRadius;
    mCheckTick = mTick;
    mCheckPosition = mFollower->position(step);
    return true;
}

void PathNavigation::_keepOutOfTheSun(PathFollower::Step &step) {
    Level &level = step.mLevel;
    if (!level.hasSkyLight() || level.getSkyLightSubtracted() >= NIGHT_DARKENING)
        return;

    const Vector3f &feet = step.mMob.getPosition();
    const Vector3i block = PathTerrain::blockAt(Vector3f(feet.x, feet.y + FEET_ROUNDING, feet.z));
    if (isUnderTheSky(level, block.x, block.y, block.z))
        return;

    const float width = step.mMob.getSize().mWidth;
    for (size_t index = 0; index < mPath.size(); ++index) {
        const Vector3i point = PathTerrain::blockOfPoint(mPath.at(index), width);
        if (isUnderTheSky(level, point.x, point.y, point.z)) {
            // the last point in the shade goes too
            mPath.truncate(index == 0 ? 0 : index - 1);
            return;
        }
    }
}

void PathNavigation::_follow(PathFollower::Step &step, MoveControl &moveControl) {
    if (!mFollower->canUpdate(step)) {
        mFollower->drift(step);
        return;
    }

    const Vector3f position = mFollower->position(step);
    const bool heldByDoor = mFollower->update(step, position);
    if (mTick - mCheckTick <= mFollower->checkTicks())
        return;

    // stuck: the goal finds the navigation done and asks for another path if it still wants one
    const float distance = mFollower->checkDistance();
    if (!heldByDoor && VectorMath::distanceSquared(mCheckPosition, position) < distance * distance)
        _stop(moveControl);
    mCheckTick = mTick;
    mCheckPosition = position;
}

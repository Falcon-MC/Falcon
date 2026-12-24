#include "World/Actor/AI/Goal/TemptGoal.h"

#include "World/Actor/AI/Goal/FloatWanderGoal.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

#include <utility>

namespace {
    // degrees a tick
    const float LOOK_YAW_RATE = 30.0f;
    const int32_t REPATH_INTERVAL = 10;
}

TemptGoal::TemptGoal(float speed, float range, BehaviorItems items, float stopDistance)
        : mSpeed(speed), mRange(range), mItems(std::move(items)), mStopDistanceSquared(stopDistance * stopDistance) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool TemptGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return !mItems.isEmpty() && mItems.findNearestHolder(owner, mob, mRange) != nullptr;
}

void TemptGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTicksUntilRepath = 0;
}

void TemptGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}

void TemptGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const ServerPlayer *tempter = mItems.findNearestHolder(owner, mob, mRange);
    if (tempter == nullptr)
        return;

    mob.getLookControl().setLookAt(*tempter, LOOK_YAW_RATE);
    if (mob.distanceSquaredTo(*tempter) <= mStopDistanceSquared) {
        mob.getNavigation().stop(mob);
        return;
    }

    if (--mTicksUntilRepath > 0)
        return;

    mTicksUntilRepath = REPATH_INTERVAL;
    mob.getNavigation().moveTo(tempter->getPosition(), mSpeed);
}

FloatTemptGoal::FloatTemptGoal(float speed, float range, BehaviorItems items, float stopDistance, bool vertically)
        : TemptGoal(speed, range, std::move(items), stopDistance), mStopDistance(stopDistance),
          mVertically(vertically) {}

void FloatTemptGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const ServerPlayer *tempter = mItems.findNearestHolder(owner, mob, mRange);
    if (tempter == nullptr)
        return;

    mob.getLookControl().setLookAt(*tempter, LOOK_YAW_RATE);
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(*tempter);
    const Vector3f position = mob.getPosition();
    const Vector3f delta((box.mMinX + box.mMaxX) * 0.5f - position.x,
                         mVertically ? (box.mMinY + box.mMaxY) * 0.5f - position.y : 0.0f,
                         (box.mMinZ + box.mMaxZ) * 0.5f - position.z);
    const float reach = (box.mMaxX - box.mMinX + mob.getSize().mWidth) * 0.5f + mStopDistance;
    if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z >= reach * reach)
        FloatWanderGoal::push(mob, delta, mSpeed);
}

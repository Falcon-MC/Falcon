#include "World/Actor/AI/Goal/MoveAroundTargetGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/AI/Goal/JumpAroundTargetGoal.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"

#include <cmath>
#include <utility>

MoveAroundTargetGoal::MoveAroundTargetGoal(Settings settings)
        : mSettings(std::move(settings)), mRandom(std::random_device{}()) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool MoveAroundTargetGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getTarget(owner) == nullptr)
        return false;
    return mSettings.mFilters == nullptr || EntityFilter::test(*mSettings.mFilters, owner, mob, &mob);
}

bool MoveAroundTargetGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return !mob.getNavigation().isDone();
}

Vector3f MoveAroundTargetGoal::pointBefore(const Vector3f &from, const Vector3f &to, float distance) {
    const Vector3f way(to.x - from.x, to.y - from.y, to.z - from.z);
    const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    const float part = length < 0.0001f ? 0.0f : (length - distance) / length;
    return Vector3f(from.x + way.x * part, from.y + way.y * part, from.z + way.z * part);
}

void MoveAroundTargetGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    if (target == nullptr)
        return;
    // half the time a spot drawn as the jump draws its landing, otherwise one on the straight line to the target
    if (std::bernoulli_distribution(0.5)(mRandom)) {
        mob.getNavigation().moveTo(
                JumpAroundTargetGoal::positionAroundTarget(*target, mSettings.mSpreadDegrees, mSettings.mMinDistance,
                                                           mSettings.mMaxDistance, mRandom),
                mSettings.mSpeed);
        return;
    }

    const float kept = mSettings.mMinDistance
                       + (mSettings.mMaxDistance - mSettings.mMinDistance)
                                 * std::uniform_real_distribution<float>(0.0f, 1.0f)(mRandom);
    mob.getNavigation().moveTo(pointBefore(mob.getPosition(), target->getPosition(), kept), mSettings.mSpeed);
}

void MoveAroundTargetGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().stop(mob);
}

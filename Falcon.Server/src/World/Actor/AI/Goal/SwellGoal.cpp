#include "World/Actor/AI/Goal/SwellGoal.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Mob/Hostile/CreeperActor.h"
#include "Network/ServerNetworkHandler.h"

SwellGoal::SwellGoal(const Settings &settings) : mSettings(settings) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool SwellGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *creeper = dynamic_cast<const CreeperActor *>(&mob);
    if (creeper == nullptr)
        return false;
    if (creeper->getSwellDirection() > 0)
        return true;

    const Actor *target = mob.getTarget(owner);
    return target != nullptr && mob.boxDistanceTo(*target) < mSettings.mStartDistance && mob.canSee(owner, *target);
}

void SwellGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getNavigation().stop(mob);
    const Actor *target = mob.getTarget(owner);
    mTargetRuntimeId = target == nullptr ? 0 : target->getRuntimeId();
}

void SwellGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;

    mTargetRuntimeId = 0;
}

void SwellGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    auto *creeper = dynamic_cast<CreeperActor *>(&mob);
    const Actor *target = mTargetRuntimeId == 0 ? nullptr : MobActor::findActor(owner, mTargetRuntimeId);
    if (creeper == nullptr || target == nullptr)
        return;

    // swells while its fuse is lit and the target stays close and in sight; the creeper's own tick follows the fuse
    const bool swells = mob.getFlags().get(ActorFlag::Ignited) && mob.boxDistanceTo(*target) <= mSettings.mStopDistance
                        && mob.canSee(owner, *target);
    creeper->setSwellDirection(swells ? 1 : -1);
}

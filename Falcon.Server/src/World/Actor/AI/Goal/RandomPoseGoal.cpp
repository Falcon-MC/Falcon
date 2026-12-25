#include "World/Actor/AI/Goal/RandomPoseGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <random>

namespace {
    bool roll(float chance) {
        static std::mt19937 random(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < chance;
    }
}

RandomPoseGoal::RandomPoseGoal(ActorFlag flag, float startChance, float stopChance, int32_t minimumTicks,
                               int32_t cooldown)
        : mFlag(flag), mStartChance(startChance), mStopChance(stopChance), mMinimumTicks(minimumTicks),
          mCooldown(cooldown) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool RandomPoseGoal::_canRest(ServerNetworkHandler &owner, MobActor &mob) const {
    if (!mob.isOnGround() || mob.isRiding() || mob.isSitting() || mob.getTarget(owner) != nullptr)
        return false;
    const auto contact = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
    return !contact.water && !contact.lava;
}

bool RandomPoseGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return owner.getCurrentTick() >= mNextUse && roll(mStartChance) && _canRest(owner, mob);
}

bool RandomPoseGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return _canRest(owner, mob) && (owner.getCurrentTick() < mEarliestStop || !roll(mStopChance));
}

void RandomPoseGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mEarliestStop = owner.getCurrentTick() + mMinimumTicks;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
    mob.getFlags().set(mFlag, true);
    owner.syncActorFlags(mob);
}

void RandomPoseGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mNextUse = owner.getCurrentTick() + mCooldown;
    mob.getFlags().set(mFlag, mFlag == ActorFlag::Sitting && mob.isSitting());
    owner.syncActorFlags(mob);
}

#include "World/Actor/AI/Goal/PlayDeadGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/MobEffect.h"

#include <algorithm>
#include <random>

PlayDeadGoal::PlayDeadGoal(Settings settings) : mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look
                            | (uint8_t) GoalControlFlag::Jump | (uint8_t) GoalControlFlag::Target);
}

bool PlayDeadGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getHurtCount() == mLastHurtCount)
        return false;
    mLastHurtCount = mob.getHurtCount();
    if (std::none_of(mSettings.mDamageCauses.begin(), mSettings.mDamageCauses.end(), [&](const std::string &cause) {
            return DamageCause::matches(cause, mob.getLastHurtSource());
        }))
        return false;
    if (mSettings.mFilters != nullptr && !EntityFilter::test(*mSettings.mFilters, owner, mob))
        return false;
    if ((int32_t) mob.getHealth() < mSettings.mForceBelowHealth)
        return true;

    static std::mt19937 random(std::random_device{}());
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(random) >= mSettings.mChance)
        return false;
    return mob.getLastDamageAmount() >
           std::uniform_int_distribution<int32_t>(mSettings.mMinDamage, mSettings.mMaxDamage)(random);
}

bool PlayDeadGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &) {
    return owner.getCurrentTick() < mEndTick;
}

void PlayDeadGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mEndTick = owner.getCurrentTick() + mSettings.mDuration;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
    mob.clearTarget();
    if (mSettings.mRegeneration)
        owner.addEffect(mob, MobEffectId::Regeneration, 0, mSettings.mDuration);
    mob.getFlags().set(ActorFlag::PlayingDead, true);
    owner.syncActorFlags(mob);
}

void PlayDeadGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mLastHurtCount = mob.getHurtCount();
    mob.getFlags().set(ActorFlag::PlayingDead, false);
    owner.syncActorFlags(mob);
}

#include "World/Actor/AI/Goal/HurtByTargetGoal.h"

#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

#include <utility>

HurtByTargetGoal::HurtByTargetGoal(std::shared_ptr<json::Value> filters)
        : Goal(Category::Target), mFilters(std::move(filters)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Target);
}

bool HurtByTargetGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getHurtCount() == mHandledHurtCount || mob.getLastHurtBy() == 0)
        return false;

    const Actor *attacker = MobActor::findActor(owner, mob.getLastHurtBy());
    if (attacker == nullptr || !mob.canTarget(*attacker)
        || (mFilters != nullptr && !EntityFilter::test(*mFilters, owner, mob, attacker))) {
        mHandledHurtCount = mob.getHurtCount();
        return false;
    }

    return true;
}

bool HurtByTargetGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.getTarget(owner) != nullptr)
        return true;
    mob.clearTarget();
    return false;
}

void HurtByTargetGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mHandledHurtCount = mob.getHurtCount();
    mob.setTarget(owner, mob.getLastHurtBy());
}

void HurtByTargetGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    // the target outlives the goal, as with the one that looks for prey
    (void) owner;
    (void) mob;
}

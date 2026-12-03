#include "World/Actor/AI/Goal/DefendTrustedTargetGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/Passive/FoxActor.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <utility>

DefendTrustedTargetGoal::DefendTrustedTargetGoal(float radius, bool mustSee, std::string sound,
                                               std::shared_ptr<json::Value> onDefend)
        : mRadiusSquared(radius * radius), mMustSee(mustSee), mSound(std::move(sound)),
          mOnDefend(std::move(onDefend)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Target);
}

bool DefendTrustedTargetGoal::_canDefendAgainst(ServerNetworkHandler &owner, MobActor &mob,
                                                const Actor &attacker) const {
    const auto *fox = dynamic_cast<const FoxActor *>(&mob);
    return fox != nullptr && !fox->trusts(attacker) && mob.canTarget(attacker)
           && mob.distanceSquaredTo(attacker) <= mRadiusSquared && (!mMustSee || mob.canSee(owner, attacker));
}

bool DefendTrustedTargetGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *fox = dynamic_cast<const FoxActor *>(&mob);
    if (fox == nullptr)
        return false;

    mAttacker = 0;
    mDefendTick = mLastDefendedTick;
    for (const auto &entry: owner.getPlayers()) {
        const ServerPlayer &player = entry.second;
        if (!player.isSpawned() || !player.sharesLevelWith(mob) || !fox->trusts(player))
            continue;

        const uint64_t attackerId = player.getLastHurtByRuntimeId();
        const int64_t hit = player.getLastHurtByTick();
        if (attackerId == 0 || hit <= mDefendTick || mob.distanceSquaredTo(player) > mRadiusSquared)
            continue;
        const Actor *attacker = MobActor::findActor(owner, attackerId);
        if (attacker != nullptr && _canDefendAgainst(owner, mob, *attacker)) {
            mAttacker = attackerId;
            mDefendTick = hit;
        }
    }
    return mAttacker != 0;
}

bool DefendTrustedTargetGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    return target != nullptr && target->getRuntimeId() == mAttacker && _canDefendAgainst(owner, mob, *target);
}

void DefendTrustedTargetGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mLastDefendedTick = mDefendTick;
    const Actor *previous = mob.getTarget(owner);
    if (!mob.setTarget(owner, mAttacker))
        return;
    if (previous == nullptr || previous->getRuntimeId() != mAttacker) {
        mob.playDefinitionSound(owner, mSound);
        EntityEvents::fireTrigger(owner, mob, mOnDefend.get());
    }
}

void DefendTrustedTargetGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    if (target != nullptr && target->getRuntimeId() == mAttacker && !_canDefendAgainst(owner, mob, *target))
        mob.clearTarget();
}

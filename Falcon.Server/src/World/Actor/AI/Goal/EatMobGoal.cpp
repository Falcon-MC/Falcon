#include "World/Actor/AI/Goal/EatMobGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <cmath>
#include <utility>

EatMobGoal::EatMobGoal(float speed, float maxRange, float reach, float pull, int32_t duration, std::string sound,
                       std::string lootTable)
        : MeleeAttackGoal(speed, maxRange, 0, reach * reach), mPull(pull), mDuration(duration),
          mSound(std::move(sound)), mLootTable(std::move(lootTable)) {}

bool EatMobGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const auto *target = dynamic_cast<const ServerActor *>(mob.getTarget(owner));
    return target != nullptr && !target->isInvulnerable() && MeleeAttackGoal::canUse(owner, mob);
}

void EatMobGoal::_reset(ServerNetworkHandler &owner, MobActor &mob) {
    mRemaining = 0;
    mPrey = 0;
    if (mob.getFlags().get(ActorFlag::EatingMob)) {
        mob.getFlags().set(ActorFlag::EatingMob, false);
        owner.syncActorFlags(mob);
    }
}

void EatMobGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    _reset(owner, mob);
    MeleeAttackGoal::stop(owner, mob);
}

void EatMobGoal::_tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) {
    const float distanceSquared = mob.distanceSquaredTo(target);
    if (distanceSquared > mAttackRangeSquared || !mob.canSee(owner, target))
        return;

    mRemaining = mDuration;
    mPrey = target.getUniqueId();
    mob.getNavigation().stop(mob);
    mob.getFlags().set(ActorFlag::EatingMob, true);
    owner.syncActorFlags(mob);
    if (!mSound.empty())
        owner.playLevelSound(owner.getLevelFor(mob), mSound, mob.getPosition(), mob.getIdentifier());

    if (distanceSquared > 0.0f) {
        const Vector3f &origin = mob.getPosition();
        const Vector3f &prey = target.getPosition();
        const float scale = mPull / std::sqrt(distanceSquared);
        target.setMotion({(origin.x - prey.x) * scale, (origin.y - prey.y) * scale, (origin.z - prey.z) * scale});
    }
}

void EatMobGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (mRemaining == 0) {
        MeleeAttackGoal::tick(owner, mob);
        return;
    }

    Actor *target = mob.getTarget(owner);
    if (target == nullptr || target->getUniqueId() != mPrey || !mob.canSee(owner, *target)) {
        _reset(owner, mob);
        return;
    }
    mob.getLookControl().setLookAt(target->getPosition());
    if (--mRemaining > 0)
        return;

    if (mob.distanceSquaredTo(*target) <= mAttackRangeSquared) {
        Level &level = owner.getLevelFor(mob);
        const bool drops = owner.getWorldFor(mob).getOverworld().getGameRules().getBool("domobloot");
        const auto loot = drops ? mob.rollLoot(owner, mLootTable, target) : std::vector<ItemStack>{};
        owner.removeActor(mPrey);
        mob.clearTarget();
        for (const ItemStack &item: loot)
            owner.dropItem(level, mob.getPosition(), item, Vector3f(), 10);
    }
    _reset(owner, mob);
}

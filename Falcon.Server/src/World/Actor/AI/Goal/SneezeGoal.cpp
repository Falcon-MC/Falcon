#include "World/Actor/AI/Goal/SneezeGoal.h"

#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <random>

namespace {
    bool roll(float chance) {
        static std::mt19937 random(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < chance;
    }
}

SneezeGoal::SneezeGoal(Settings settings) : mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool SneezeGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return owner.getCurrentTick() >= mNextUse && mob.isOnGround() && roll(mSettings.mProbability);
}

bool SneezeGoal::canContinueToUse(ServerNetworkHandler &, MobActor &) {
    return mRemaining > 0;
}

void SneezeGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mRemaining = std::max(1, mSettings.mPrepareTicks);
    mob.getNavigation().stop(mob);
    mob.getFlags().set(ActorFlag::Sneezing, true);
    owner.syncActorFlags(mob);
    mob.playDefinitionSound(owner, mSettings.mPrepareSound);
}

void SneezeGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mRemaining != 0)
        return;

    Level &level = owner.getLevelFor(mob);
    Vector3f mouth = mob.getPosition();
    mouth.y += mob.getSize().mHeight * 0.85f;
    owner.spawnParticleEffect(level, "minecraft:sneeze", mouth);
    mob.playDefinitionSound(owner, mSettings.mSound);
    if (!mSettings.mLootTable.empty() && roll(mSettings.mDropChance)) {
        for (const ItemStack &stack: mob.rollLoot(owner, mSettings.mLootTable)) {
            owner.dropItem(level, mob.getPosition(), stack, ItemActorHandler::randomDropMotion(),
                           ItemActorHandler::DROP_PICKUP_DELAY);
        }
    }

    const float radius = mSettings.mRadius;
    if (radius <= 0.0f || mSettings.mAffected.empty())
        return;
    owner.forEachActorNear(mob.getPosition(), radius, [&](ServerActor &actor) {
        auto *other = dynamic_cast<MobActor *>(&actor);
        if (other == nullptr || other == &mob || !other->isAlive() || !other->sharesLevelWith(mob))
            return;
        const float distance = mob.distanceSquaredTo(*other);
        if (distance > radius * radius)
            return;
        const bool startles = std::any_of(mSettings.mAffected.begin(), mSettings.mAffected.end(), [&](const auto &entry) {
            return (entry.mMaxDistance <= 0.0f || distance <= entry.mMaxDistance * entry.mMaxDistance)
                   && (entry.mFilters == nullptr || EntityFilter::test(*entry.mFilters, owner, mob, other));
        });
        if (startles)
            other->getJumpControl().jump();
    });
}

void SneezeGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mRemaining = 0;
    mNextUse = owner.getCurrentTick() + mSettings.mCooldown;
    mob.getFlags().set(ActorFlag::Sneezing, false);
    owner.syncActorFlags(mob);
}

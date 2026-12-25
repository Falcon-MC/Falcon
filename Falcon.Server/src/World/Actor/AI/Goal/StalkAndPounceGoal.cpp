#include "World/Actor/AI/Goal/StalkAndPounceGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <cmath>

StalkAndPounceGoal::StalkAndPounceGoal(Settings settings)
        : MeleeAttackGoal(settings.mSpeed, settings.mStalkRange, 0, settings.mStrikeRange * settings.mStrikeRange),
          mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look
                            | (uint8_t) GoalControlFlag::Jump);
}

bool StalkAndPounceGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return mob.isOnGround() && MeleeAttackGoal::canUse(owner, mob)
           && !LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition()).water;
}

bool StalkAndPounceGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mPhase == Phase::Stuck || mPhase == Phase::Leaping)
        return true;
    return mPhase != Phase::Finished && MeleeAttackGoal::canUse(owner, mob);
}

void StalkAndPounceGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mUntilRepath = 0;
    const Actor *target = mob.getTarget(owner);
    if (mSettings.mSetPersistent && target != nullptr && target->isPlayer())
        mob.setPersistent(true);
    _setPhase(owner, mob, Phase::Stalking);
}

void StalkAndPounceGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    MeleeAttackGoal::stop(owner, mob);
    _setPhase(owner, mob, Phase::Finished);
}

void StalkAndPounceGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    Actor *target = mob.getTarget(owner);
    if (mPhase == Phase::Leaping) {
        if (mob.isOnGround() || ++mPhaseTicks >= 40)
            _land(owner, mob, target);
        return;
    }
    if (mPhase == Phase::Stuck) {
        if (++mPhaseTicks >= mSettings.mStuckTicks)
            _setPhase(owner, mob, Phase::Finished);
        return;
    }
    if (target == nullptr || mPhase == Phase::Finished)
        return;

    const Vector3f &position = mob.getPosition();
    const Vector3f &goal = target->getPosition();
    const bool inRange = mob.distanceSquaredTo(*target) <= mSettings.mPounceRange * mSettings.mPounceRange;
    if (!inRange || !mob.canSee(owner, *target)) {
        if (mPhase != Phase::Stalking)
            _setPhase(owner, mob, Phase::Stalking);
        if (--mUntilRepath <= 0) {
            mUntilRepath = 10;
            mob.getNavigation().moveTo(*target, mSettings.mSpeed);
        }
        return;
    }

    if (mPhase != Phase::Interested) {
        _setPhase(owner, mob, Phase::Interested);
        mob.getNavigation().stop(mob);
    }
    if (++mPhaseTicks < mSettings.mInterestTicks || !mob.isOnGround())
        return;

    const float dx = goal.x - position.x;
    const float dz = goal.z - position.z;
    const float length = std::sqrt(dx * dx + dz * dz);
    const float scale = length > 0.0001f ? mSettings.mLeapForce / length : 0.0f;
    const Vector3f motion = mob.getMotion();
    mob.setMotion({motion.x + dx * scale, motion.y + mSettings.mLeapHeight, motion.z + dz * scale});
    mob.setOnGround(false);
    _setPhase(owner, mob, Phase::Leaping);
}

void StalkAndPounceGoal::_setPhase(ServerNetworkHandler &owner, MobActor &mob, Phase phase) {
    mPhase = phase;
    mPhaseTicks = 0;
    mob.getFlags().set(ActorFlag::Stalking, phase == Phase::Stalking);
    mob.getFlags().set(ActorFlag::Interested, phase == Phase::Interested);
    mob.getFlags().set(ActorFlag::Stunned, phase == Phase::Stuck);
    mob.setImmuneToFallDamage(phase == Phase::Leaping);
    owner.syncActorFlags(mob);
}

void StalkAndPounceGoal::_land(ServerNetworkHandler &owner, MobActor &mob, Actor *target) {
    if (mob.isOnGround() && target != nullptr && target->isAlive()
        && mob.distanceSquaredTo(*target) <= mAttackRangeSquared && mob.canSee(owner, *target)) {
        _attack(owner, mob, *target);
        _setPhase(owner, mob, Phase::Finished);
        return;
    }

    bool stuck = false;
    if (mob.isOnGround() && mSettings.mStuckBlocks != nullptr) {
        const auto previous = mob.hasEventBlock() ? std::optional<Vector3i>(mob.getEventBlock()) : std::nullopt;
        const Vector3f &position = mob.getPosition();
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t z = (int32_t) std::floor(position.z);
        const int32_t y = (int32_t) std::floor(position.y - 0.01f);
        mob.setEventBlock({x, y, z});
        stuck = EntityFilter::test(*mSettings.mStuckBlocks, owner, mob);
        if (previous.has_value())
            mob.setEventBlock(*previous);
        else
            mob.clearEventBlock();
    }
    _setPhase(owner, mob, stuck ? Phase::Stuck : Phase::Finished);
}

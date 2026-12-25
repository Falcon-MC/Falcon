#include "World/Actor/AI/Goal/RollGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <random>

namespace {
    constexpr int32_t LAST_ROLL_TICK = 32;
    constexpr float BOUNCE = 0.27f;

    bool canRoll(ServerNetworkHandler &owner, const MobActor &mob) {
        const auto contact = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
        return !mob.isRiding() && !contact.water && !contact.lava;
    }
}

RollGoal::RollGoal(float probability) : mProbability(probability) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look
                            | (uint8_t) GoalControlFlag::Jump);
}

bool RollGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    static std::mt19937 random(std::random_device{}());
    return mob.isOnGround() && std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < mProbability
           && canRoll(owner, mob);
}

bool RollGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return mElapsedTicks <= LAST_ROLL_TICK && canRoll(owner, mob);
}

void RollGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mElapsedTicks = 0;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
    mob.getFlags().set(ActorFlag::Rolling, true);
    owner.syncActorFlags(mob);
}

void RollGoal::tick(ServerNetworkHandler &, MobActor &mob) {
    Vector3f motion = mob.getMotion();
    if (mElapsedTicks == 0) {
        const float yaw = mob.getRotation().y;
        const float impulse = mob.getFlags().get(ActorFlag::Baby) ? 0.1f : 0.2f;
        motion.x -= MovementPhysics::mojangSinDegrees(yaw) * impulse;
        motion.z += MovementPhysics::mojangCosDegrees(yaw) * impulse;
        motion.y = BOUNCE;
        mRollingMotion = motion;
    } else if (mElapsedTicks == 7 || mElapsedTicks == 15 || mElapsedTicks == 23) {
        motion.x = 0.0f;
        motion.z = 0.0f;
        if (mob.isOnGround())
            motion.y = BOUNCE;
    } else {
        motion.x = mRollingMotion.x;
        motion.z = mRollingMotion.z;
    }
    ++mElapsedTicks;
    mob.setMotion(motion);
}

void RollGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getFlags().set(ActorFlag::Rolling, false);
    owner.syncActorFlags(mob);
}

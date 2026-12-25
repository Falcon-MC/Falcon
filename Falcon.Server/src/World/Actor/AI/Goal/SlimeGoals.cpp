#include "World/Actor/AI/Goal/SlimeGoals.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <random>

namespace {
    const float FLOAT_JUMP_CHANCE = 0.8f;
    const float FLOAT_SPEED = 1.2f;
    const float KEEP_JUMPING_SPEED = 1.0f;
    const int32_t RANDOM_DIRECTION_MIN_TICKS = 40;
    const int32_t RANDOM_DIRECTION_EXTRA_TICKS = 60;
    const int32_t ATTACK_TIRED_TICKS = 300;
    // degrees a tick, the default x_max_rotation and y_max_rotation
    const float ATTACK_LOOK_RATE = 10.0f;
    const float FULL_TURN = 360.0f;

    std::mt19937 &slimeGoalRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    bool inLiquid(ServerNetworkHandler &owner, const MobActor &mob) {
        const LiquidContact contact = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
        return contact.water || contact.lava;
    }

    // a hopping mob goes where it faces: the position does not count
    void askMove(MobActor &mob, float speed) {
        mob.getMoveControl().setWantedPosition(mob.getPosition(), speed);
    }
}

SlimeFloatGoal::SlimeFloatGoal() {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Jump | (uint8_t) GoalControlFlag::Move);
}

bool SlimeFloatGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return inLiquid(owner, mob);
}

void SlimeFloatGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(slimeGoalRandom()) < FLOAT_JUMP_CHANCE)
        mob.getJumpControl().jump();
    askMove(mob, FLOAT_SPEED);
}

SlimeKeepOnJumpingGoal::SlimeKeepOnJumpingGoal() {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Jump | (uint8_t) GoalControlFlag::Move);
}

bool SlimeKeepOnJumpingGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return !mob.isRiding();
}

void SlimeKeepOnJumpingGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    askMove(mob, KEEP_JUMPING_SPEED);
}

SlimeRandomDirectionGoal::SlimeRandomDirectionGoal() {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Look);
}

bool SlimeRandomDirectionGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return mob.getTarget(owner) == nullptr && (mob.isOnGround() || inLiquid(owner, mob));
}

void SlimeRandomDirectionGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    if (--mNextChange <= 0) {
        mNextChange = RANDOM_DIRECTION_MIN_TICKS
                      + std::uniform_int_distribution<int32_t>(0, RANDOM_DIRECTION_EXTRA_TICKS - 1)(slimeGoalRandom());
        mYaw = std::uniform_real_distribution<float>(0.0f, FULL_TURN)(slimeGoalRandom());
    }
    // the head leads the body by one turn
    mob.getLookControl().setWantedRotation(0.0f, LookControl::turnTowards(mob.getRotation().y, mYaw, mob.getMaxTurn()),
                                           FULL_TURN, FULL_TURN);
}

SlimeAttackGoal::SlimeAttackGoal() {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Look);
}

bool SlimeAttackGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    return target != nullptr && target->isAlive();
}

bool SlimeAttackGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return canUse(owner, mob) && mTiredTicks > 0;
}

void SlimeAttackGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTiredTicks = ATTACK_TIRED_TICKS;
}

void SlimeAttackGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    if (target == nullptr)
        return;

    --mTiredTicks;
    mob.getLookControl().setLookAt(*target, ATTACK_LOOK_RATE, ATTACK_LOOK_RATE);
}

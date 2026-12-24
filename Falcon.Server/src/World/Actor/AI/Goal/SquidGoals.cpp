#include "World/Actor/AI/Goal/SquidGoals.h"

#include "World/Actor/Mob/Passive/AbstractSquidActor.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Level.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>
#include <random>

namespace {
    const float TWO_PI = 6.2831855f;

    const float SWIM_SPEED = 0.025f;
    const float CLIMB_SHARE = 0.1f;
    const int32_t DIRECTION_TICKS = 200;
    const float BAND_BOTTOM = 5.0f;
    const float BAND_TOP = 1.5f;
    const float BED_MARGIN = 0.5f;

    const char *const FLEE_PARTICLE = "minecraft:squid_flee_particle";
    const int32_t FLEE_PARTICLE_TICKS = 10;
    const int32_t FLEE_MEMORY_TICKS = 60;
    const float FLEE_RANGE = 10.0f;
    const float FLEE_SPEED = 0.15f;
    const float FLEE_LOOKAHEAD = 3.0f;

    const float RANDOM_SPEED = 0.2f;
    const float RANDOM_CLIMB = 0.1f;
    const float GROUND_LOOKAHEAD = 5.0f;
    const float GROUND_SPEED = 0.0025f;

    // of the 30 degrees it turns by to avoid blocks
    const float TURN_COSINE = 0.8660254f;
    const float TURN_SINE = 0.5f;

    struct SwimBand {
        float mMin;
        float mMax;
    };

    float unit() {
        static std::mt19937 generator(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(generator);
    }

    AbstractSquidActor *squidOf(MobActor &mob) {
        return dynamic_cast<AbstractSquidActor *>(&mob);
    }

    bool isInWater(ServerNetworkHandler &owner, const MobActor &mob) {
        return MobTravelSystem::liquidAround(owner.getLevelFor(mob), mob).water;
    }

    Vector3f normalized(const Vector3f &direction) {
        const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y
                                       + direction.z * direction.z);
        if (length <= 0.0f)
            return direction;
        return Vector3f(direction.x / length, direction.y / length, direction.z / length);
    }

    Vector3f scaled(const Vector3f &direction, float scale) {
        return Vector3f(direction.x * scale, direction.y * scale, direction.z * scale);
    }

    Vector3f randomDirection() {
        const float angle = unit() * TWO_PI;
        return Vector3f(std::cos(angle) * RANDOM_SPEED, unit() * RANDOM_SPEED - RANDOM_CLIMB,
                        std::sin(angle) * RANDOM_SPEED);
    }

    // the heights a squid keeps to, under the surface and over the sea bed
    SwimBand bandOf(Level &level, const MobActor &mob) {
        const Vector3f position = mob.getPosition();
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t z = (int32_t) std::floor(position.z);
        int32_t surface = (int32_t) std::floor(position.y);
        const auto bed = (float) level.getAboveTopSolidBlock(x, surface, z);
        while (surface <= level.getMaxY()) {
            const BlockState *state = level.peekBlockPtr(x, surface, z);
            if (state == nullptr || !LiquidView(*state).isWater())
                break;
            ++surface;
        }

        SwimBand band{(float) surface - BAND_BOTTOM, (float) surface - BAND_TOP};
        if (bed > band.mMax)
            band.mMax = bed + BED_MARGIN;
        if (bed > band.mMin)
            band.mMin = bed + BED_MARGIN;
        return band;
    }

    bool isBlocked(Level &level, const MobActor &mob, const Vector3f &direction, float distance, BlockClipHit &hit) {
        const Vector3f from = mob.getPosition();
        const Vector3f to(from.x + direction.x * distance, from.y + direction.y * distance,
                          from.z + direction.z * distance);
        return BlockClip::clip(level, from, to, &mob, hit);
    }

    // normalized; with blocks ahead it turns to a free side, level. False with both sides blocked too: it is then
    // the side that goes further
    bool avoidBlocks(Level &level, const MobActor &mob, float distance, Vector3f &direction) {
        direction = normalized(direction);
        BlockClipHit ahead;
        if (!isBlocked(level, mob, direction, distance, ahead))
            return true;

        const Vector3f left(direction.x * TURN_COSINE + direction.z * TURN_SINE, 0.0f,
                            direction.z * TURN_COSINE - direction.x * TURN_SINE);
        const Vector3f right(direction.x * TURN_COSINE - direction.z * TURN_SINE, 0.0f,
                             direction.z * TURN_COSINE + direction.x * TURN_SINE);
        BlockClipHit leftHit;
        BlockClipHit rightHit;
        const bool leftBlocked = isBlocked(level, mob, left, distance, leftHit);
        const bool rightBlocked = isBlocked(level, mob, right, distance, rightHit);
        if (leftBlocked && rightBlocked) {
            const Vector3f position = mob.getPosition();
            const bool rightIsFurther = VectorMath::distanceSquared(rightHit.mPosition, position)
                                        > VectorMath::distanceSquared(leftHit.mPosition, position);
            direction = rightIsFurther ? right : left;
            return false;
        }
        const bool turnsLeft = leftBlocked == rightBlocked ? unit() < 0.5f : rightBlocked;
        direction = turnsLeft ? left : right;
        return true;
    }

    const Actor *recentAttacker(ServerNetworkHandler &owner, const MobActor &mob) {
        if (mob.getLastHurtBy() == 0 || owner.getCurrentTick() - mob.getLastHurtTick() >= FLEE_MEMORY_TICKS)
            return nullptr;
        return MobActor::findActor(owner, mob.getLastHurtBy());
    }
}

bool SquidIdleGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return squidOf(mob) != nullptr && isInWater(owner, mob);
}

void SquidIdleGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTicks = DIRECTION_TICKS;
}

void SquidIdleGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    AbstractSquidActor &squid = *squidOf(mob);
    const bool isOld = mTicks++ >= DIRECTION_TICKS;
    // it only leaves a direction early when that takes it out of its band by the top
    if (!isOld && squid.getSwimDirection().y <= 0.0f)
        return;

    const SwimBand band = bandOf(owner.getLevelFor(mob), mob);
    const float height = mob.getPosition().y;
    if (!isOld && height <= band.mMax)
        return;

    mTicks = 0;
    const float climb = ((band.mMax - band.mMin) * unit() + band.mMin - height) * CLIMB_SHARE;
    squid.setSwimDirection(scaled(normalized(Vector3f(unit() - 0.5f, climb, unit() - 0.5f)), SWIM_SPEED));
}

bool SquidFleeGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *attacker = squidOf(mob) == nullptr ? nullptr : recentAttacker(owner, mob);
    return attacker != nullptr && isInWater(owner, mob)
           && VectorMath::distanceSquared(attacker->getPosition(), mob.getPosition()) < FLEE_RANGE * FLEE_RANGE;
}

void SquidFleeGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mTicks = 0;
}

void SquidFleeGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *attacker = recentAttacker(owner, mob);
    if (attacker == nullptr)
        return;

    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    const Vector3f danger = attacker->getPosition();
    Vector3f direction(position.x - danger.x, position.y - danger.y, position.z - danger.z);
    if (avoidBlocks(level, mob, FLEE_LOOKAHEAD, direction)) {
        direction = scaled(normalized(direction), FLEE_SPEED);
        if (direction.y > 0.0f && position.y > bandOf(level, mob).mMax)
            direction.y = 0.0f;
        squidOf(mob)->setSwimDirection(direction);
    }

    if (++mTicks % FLEE_PARTICLE_TICKS == FLEE_PARTICLE_TICKS / 2)
        owner.spawnParticleEffect(level, FLEE_PARTICLE, position);
}

bool SquidMoveAwayFromGroundGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return squidOf(mob) != nullptr && (mob.isOnGround() || mob.hasHorizontalCollision());
}

void SquidMoveAwayFromGroundGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    Vector3f direction = randomDirection();
    avoidBlocks(owner.getLevelFor(mob), mob, GROUND_LOOKAHEAD, direction);
    squidOf(mob)->setSwimDirection(scaled(direction, GROUND_SPEED));
}

bool SquidDiveGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (squidOf(mob) == nullptr || isInWater(owner, mob))
        return false;

    const Vector3f position = mob.getPosition();
    const BlockState *below = owner.getLevelFor(mob).peekBlockPtr((int32_t) std::floor(position.x),
                                                                  (int32_t) std::floor(position.y) - 1,
                                                                  (int32_t) std::floor(position.z));
    return below == nullptr || !BlockSupport::isSolid(*below);
}

void SquidDiveGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    squidOf(mob)->setSwimDirection(
            scaled(normalized(Vector3f(unit() - 0.5f, -1.0f, unit() - 0.5f)), SWIM_SPEED));
}

bool SquidOutOfWaterGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return squidOf(mob) != nullptr && !isInWater(owner, mob);
}

void SquidOutOfWaterGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    const Vector3f direction = randomDirection();
    squidOf(mob)->setSwimDirection(Vector3f(direction.x, 0.0f, direction.z));
}

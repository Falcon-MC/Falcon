#include "World/Actor/Movement/ActorMovementSystem.h"

#include "World/Actor/Movement/ActorCollisionSystem.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/DepenetrationComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/Systems/BlockClimberSystem.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/BlockCollisionEngine.h"
#include "World/Actor/Movement/BuoyancySystem.h"
#include "World/Actor/Movement/MobMovementFrictionSystem.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/PostMoveTravelVelocitySystem.h"
#include "World/Actor/Movement/PreMoveTravelVelocitySystem.h"
#include "World/Actor/Movement/RestitutionSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/LiquidSplashSystem.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>

namespace {
    const float EYE_HEIGHT_RATIO = 0.85f;
    const float CLIMB_MAX_HORIZONTAL = 0.15f;
    const float CLIMB_MAX_FALL = 0.15f;
    const float CLIMB_SPEED = 0.2f;
    const float SPEED_PROBE_DEPTH = 0.5f;
    const float GROUND_PROBE_DEPTH = 1.0f;
    // the game bounces on the block the box rests on, however low its top is
    const float SUPPORT_PROBE_DEPTH = 0.2f;
    // the air friction runs with the friction of no block
    const float NO_BLOCK_FRICTION = 1.0f;
    const float DEFAULT_BLOCK_FRICTION = 0.6f;
}

void ActorMovementSystem::tick(ServerNetworkHandler &owner, ServerActor &actor) {
    if (actor.hasKind<MobFlagComponent>()) {
        auto &mob = static_cast<MobActor &>(actor);
        if (!mob.getRideControl().mSteered) {
            _travelMob(owner, mob);
            return;
        }
        LiquidSplashSystem::tick(owner, mob, MobTravelSystem::liquidAround(owner.getLevelFor(mob), mob),
                                 mob.getSize().mHeight);
    }
    _travel(owner, actor, true);
}

void ActorMovementSystem::_travelMob(ServerNetworkHandler &owner, MobActor &mob) {
    if (mob.isImmobile()) {
        mob.setJumping(false);
        mob.clearLocalMoveVelocity();
        mob.setMotion(Vector3f());
        _syncMovement(owner, mob);
        return;
    }

    const PhysicsComponent physics = mob.getPhysics();
    // the game leaves out an actor whose chunk is not loaded: there is nothing to stand on yet
    const Vector3f &at = mob.getPosition();
    if (physics.mHasCollision
        && !owner.getLevelFor(mob).isChunkResident((int32_t) std::floor(at.x) >> 4, (int32_t) std::floor(at.z) >> 4))
        return;

    // a push callback can move the mob: where it stands is read after it
    if (physics.mPushable && !owner._queuePostMoveMobPush(mob)) {
        const Vector3f push = ActorPushSystem::computePush(owner, mob, mob.getMotion());
        Vector3f &pushed = mob._movementState().mPositionDelta;
        pushed.x += push.x;
        pushed.z += push.z;
    }

    Level &level = owner.getLevelFor(mob);
    const MobTravel travel = MobTravelSystem::sense(level, mob, physics);
    LiquidSplashSystem::tick(owner, mob, travel.mLiquid, mob.getSize().mHeight);
    const BuoyancyContact buoyancy = BuoyancySystem::contact(level, mob.getPosition(), physics.mBuoyancy);
    if (travel.mLiquid.lava)
        mob.resetFallDistance();

    Vector3f motion = mob.getMotion();
    MobTravelSystem::beforeMove(level, mob, physics, travel, motion);
    // a bat hanging from its block stays there
    if (travel.mKind == MobTravelKind::Float && mob.getFlags().get(ActorFlag::Resting))
        motion = Vector3f();

    Vector3f stuck;
    const bool isStuck = mob.takeStuckMultiplier(stuck);
    if (isStuck)
        motion = Vector3f(motion.x * stuck.x, motion.y * stuck.y, motion.z * stuck.z);

    AxisAlignedBB box = travel.mStart;
    ActorMoveResult result;
    if (physics.mHasCollision) {
        // a lava walker holds its height in lava: it steps onto the bank as from the ground
        const bool steps = travel.mGrounded || travel.mLavaWalking
                           || (physics.mBuoyancy.mStepsFromLiquid && buoyancy.floats());
        result = ActorCollisionSystem::move(level, box, motion, physics.mStepHeight, steps, &mob);
        _pushOutOfShapes(level, mob, travel.mStart, physics.mStepHeight, steps, box, result);
        if (result.mStepped)
            mob.markAutoStepped();
    } else {
        box = box.offset(motion.x, motion.y, motion.z);
        result.mRequested = motion;
        result.mMoved = motion;
    }
    PostMoveTravelVelocitySystem::_commitPosition(mob, box);

    float gravity = physics.mGravity;
    const Vector3f restitution = isStuck ? Vector3f() : _bounce(level, mob, physics, motion, result, gravity);

    // a web, a bush or powder snow eats the motion; gravity and friction start again from nothing
    PostMoveTravelVelocitySystem::_resetCollisionMotion(mob, isStuck ? Vector3f() : motion, result);
    mob.setHorizontalCollision(result.mCollidedX || result.mCollidedZ);
    const float landingFallDistance =
            PostMoveTravelVelocitySystem::_updateFallDistance(mob, physics, travel.mLiquid);

    Vector3f after = mob.getMotion();
    after = Vector3f(after.x + restitution.x, after.y + restitution.y, after.z + restitution.z);
    MobTravelSystem::afterMove(owner, mob, physics, travel, buoyancy, gravity, after);
    mob.setMotion(after);

    if (physics.mBuoyancy.mEnabled)
        mob.setBuoyancyTimer(
                BuoyancySystem::advanceTimer(mob.getBuoyancyTimer(), physics.mBuoyancy, after, _random()));
    _finish(owner, mob, physics, landingFallDistance);
}

void ActorMovementSystem::_pushOutOfShapes(Level &level, MobActor &mob, const AxisAlignedBB &start, float stepHeight,
                                           bool steps, AxisAlignedBB &box, ActorMoveResult &result) {
    const entt::handle entity = mob.getLevelEntity();
    if (!entity)
        return;
    if (!result.mStartedInside) {
        entity.remove<DepenetrationComponent>();
        return;
    }

    auto &recovery = entity.get_or_emplace<DepenetrationComponent>();
    if (!BlockCollisionEngine::pushesOut(recovery))
        return;
    const BlockCollisionEngine::Result moved = BlockCollisionEngine::move(
            level, start, result.mRequested, stepHeight, steps, false, false, false, recovery, &mob);
    box = moved.mBox;
    result.mRequested = moved.mRequested;
    result.mMoved = moved.mMoved;
    result.mCollidedX = moved.mCollidedX;
    result.mCollidedY = moved.mCollidedY;
    result.mCollidedZ = moved.mCollidedZ;
    result.mOnGround = moved.mOnGround;
    result.mStepped = moved.mStepped;
}

void ActorMovementSystem::_travel(ServerNetworkHandler &owner, ServerActor &actor, bool worldStep) {
    Level &level = owner.getLevelFor(actor);
    PhysicsComponent physics = actor.getPhysics();
    if (!worldStep || (physics.mPushable && owner._queuePostMoveMobPush(actor)))
        physics.mPushable = false;
    const Vector3f position = actor._movementState().mPosition;

    const LiquidContact feet = LiquidBlocksFetch::at(level, position);
    const Vector3f eyes(position.x, position.y + actor.getSize().mHeight * EYE_HEIGHT_RATIO, position.z);
    // only floating reads the eye probe, and only with feet in water: skip the scan otherwise
    const bool eyesInWater = feet.water && LiquidBlocksFetch::at(level, eyes).water;

    const BuoyancyContact buoyancy = BuoyancySystem::contact(level, position, physics.mBuoyancy);
    // legacy push callbacks can run before collision commits the move
    Vector3f motion = PreMoveTravelVelocitySystem::apply(owner, actor, physics, feet, eyesInWater, buoyancy.floats(),
                                                         actor._movementState().mPositionDelta);

    const bool climbing = MobTravelSystem::isClimbing(level, actor, physics);
    if (climbing) {
        motion.x = std::max(-CLIMB_MAX_HORIZONTAL, std::min(CLIMB_MAX_HORIZONTAL, motion.x));
        motion.z = std::max(-CLIMB_MAX_HORIZONTAL, std::min(CLIMB_MAX_HORIZONTAL, motion.z));
        motion.y = std::max(motion.y, -CLIMB_MAX_FALL);
        if (actor.hasHorizontalCollision())
            motion.y = CLIMB_SPEED;
        actor.resetFallDistance();
    }

    Vector3f stuck;
    const bool isStuck = actor.takeStuckMultiplier(stuck);
    if (isStuck) {
        motion.x *= stuck.x;
        motion.y *= stuck.y;
        motion.z *= stuck.z;
    }

    AxisAlignedBB box = ActorPushSystem::boundingBoxOf(actor);
    ActorMoveResult result;
    if (physics.mHasCollision) {
        // a lava walker holds its height in lava: it steps onto the bank as from the ground
        const bool steps = actor.isOnGround() || (physics.mWalksInLava && feet.lava)
                           || (physics.mBuoyancy.mStepsFromLiquid && buoyancy.floats());
        result = ActorCollisionSystem::move(level, box, motion, physics.mStepHeight, steps, &actor);
        if (result.mStepped)
            actor.markAutoStepped();
    } else {
        box = box.offset(motion.x, motion.y, motion.z);
        result.mRequested = motion;
        result.mMoved = motion;
    }

    PostMoveTravelVelocitySystem::_commitPosition(actor, box);

    float gravity = physics.mGravity;
    const Vector3f restitution = isStuck ? Vector3f() : _bounce(level, actor, physics, motion, result, gravity);

    PostMoveTravelVelocitySystem::_resetCollisionMotion(actor, motion, result);
    actor.setHorizontalCollision(result.mCollidedX || result.mCollidedZ);
    if (restitution.x != 0.0f || restitution.y != 0.0f || restitution.z != 0.0f) {
        Vector3f &current = actor._movementState().mPositionDelta;
        current = Vector3f(current.x + restitution.x, current.y + restitution.y, current.z + restitution.z);
    }
    const float landingFallDistance =
            PostMoveTravelVelocitySystem::_updateFallDistance(actor, physics, feet, worldStep);

    if (physics.mGravityAfterMove && !isStuck) {
        auto &state = actor._movementState();
        Vector3f after = state.mPositionDelta;
        if (buoyancy.floats()) {
            if (physics.mBuoyancy.mApplyGravity)
                after.y -= physics.mGravity;
            after.y = BuoyancySystem::floatVelocity(after.y, state.mPosition.y, actor.getBuoyancyTimer(),
                                                    physics.mBuoyancy, buoyancy,
                                                    actor.getFlags().get(ActorFlag::Leashed));
        } else {
            PreMoveTravelVelocitySystem::applyVerticalAfterMove(after, physics, feet, gravity);
        }
        state.mPositionDelta = after;
    }

    if (physics.mDefinitionFriction && !isStuck && !feet.water && !feet.lava)
        _applyMovementFriction(level, actor, physics);

    if (worldStep && physics.mBuoyancy.mEnabled)
        actor.setBuoyancyTimer(BuoyancySystem::advanceTimer(actor.getBuoyancyTimer(), physics.mBuoyancy,
                                                            actor._movementState().mPositionDelta, _random()));

    if (isStuck) {
        actor._movementState().mPositionDelta = Vector3f(0.0f, 0.0f, 0.0f);
    } else {
        const float speedFactor = _speedFactorBelow(level, actor);
        if (speedFactor != 1.0f) {
            Vector3f &velocity = actor._movementState().mPositionDelta;
            velocity.x *= speedFactor;
            velocity.z *= speedFactor;
        }
    }

    if (worldStep)
        _finish(owner, actor, physics, landingFallDistance);
}

void ActorMovementSystem::_finish(ServerNetworkHandler &owner, ServerActor &actor, const PhysicsComponent &physics,
                                  float landingFallDistance) {
    if (physics.mBlockClimber)
        BlockClimberSystem::tick(owner, actor);
    // the goals and the controls of a mob still turn it: its move leaves at the end of the tick
    if (!actor.hasKind<MobFlagComponent>())
        _syncMovement(owner, actor);

    if (landingFallDistance <= 0.0f || actor.isImmuneToFallDamage())
        return;

    BlockContactSystem::land(owner, actor, landingFallDistance);
    actor.causeFallDamage(owner, landingFallDistance);
}

Vector3f ActorMovementSystem::_bounce(Level &level, const ServerActor &actor, const PhysicsComponent &physics,
                                      const Vector3f &motion, const ActorMoveResult &result, float &gravity) {
    if (!physics.mGravityAfterMove)
        return Vector3f();

    const Vector3f restitution = _computeRestitution(level, actor, motion, result, physics.mBounciness);
    // a real vertical bounce only gets the fraction of the gravity left after contact
    if (std::fabs(restitution.y) > RestitutionSystem::EPSILON
        && std::fabs(result.mMoved.y) > RestitutionSystem::EPSILON)
        gravity = -RestitutionSystem::correctedGravity(physics.mGravity, motion.y, result.mMoved.y);
    return restitution;
}

Vector3f ActorMovementSystem::_computeRestitution(Level &level, const ServerActor &actor, const Vector3f &velocity,
                                                  const ActorMoveResult &result, float bounciness) {
    Vector3f restitution = RestitutionSystem::compute(velocity, result, bounciness);
    // a sneaking actor lands softly on slime and beds
    if (result.mCollidedY && velocity.y < 0.0f && !actor.getFlags().get(ActorFlag::Sneaking)) {
        const Vector3f position = actor.getPosition();
        const Block *below = _blockAt(level, Vector3f(position.x, position.y - SUPPORT_PROBE_DEPTH, position.z));
        if (below != nullptr)
            RestitutionSystem::applyBlock(restitution, velocity, below->getBehavior().getLandingBounce());
    }
    return restitution;
}

void ActorMovementSystem::_applyMovementFriction(Level &level, ServerActor &actor, const PhysicsComponent &physics) {
    float friction = NO_BLOCK_FRICTION;
    if (actor.isOnGround() && !actor.discardsFriction()) {
        const Vector3f position = actor.getPosition();
        const Block *below = _blockAt(level, Vector3f(position.x, position.y - GROUND_PROBE_DEPTH, position.z));
        friction = below == nullptr ? DEFAULT_BLOCK_FRICTION : below->getFrictionFactor();
    }

    MobMovementFrictionSystem::apply(
            actor._movementState().mPositionDelta,
            MobMovementFrictionSystem::factor(friction, physics.mFrictionModifier, physics.mAirDragModifier),
            physics.mUniformAirDrag);
}

std::mt19937 &ActorMovementSystem::_random() {
    static std::mt19937 generator(std::random_device{}());
    return generator;
}

const Block *ActorMovementSystem::_blockAt(Level &level, const Vector3f &position) {
    const BlockState *state = level.peekBlockPtr((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                                 (int32_t) std::floor(position.z));
    return state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
}

float ActorMovementSystem::_speedFactorBelow(Level &level, const ServerActor &actor) {
    const Vector3f position = actor.getPosition();
    const Block *inside = _blockAt(level, position);
    if (inside != nullptr && inside->getSpeedFactor() != 1.0f)
        return inside->getSpeedFactor();

    if (!actor.isOnGround())
        return 1.0f;

    const Block *below = _blockAt(level, Vector3f(position.x, position.y - SPEED_PROBE_DEPTH, position.z));
    return below == nullptr ? 1.0f : below->getSpeedFactor();
}

void ActorMovementSystem::_syncMovement(ServerNetworkHandler &owner, ServerActor &actor) {
    if (!actor.needsMovementSync())
        return;

    // a skipped far viewer keeps the move owed: the next tick tries again
    if (owner.broadcastActorMove(actor))
        actor.markMovementSynced();
}

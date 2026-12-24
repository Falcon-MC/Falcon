#include "World/Actor/Movement/MobTravelSystem.h"

#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/MobJumpComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/BuoyancySystem.h"
#include "World/Actor/Movement/MobMovementFrictionSystem.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/Movement/Systems/BubbleColumnMovementSystem.h"
#include "World/Actor/Movement/Systems/ClimbOutOfLiquidSystem.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockTypeIds.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

using namespace MovementPhysics;

namespace {
    const float DEGREES_TO_RADIANS = 0.017453292f;
    const float MIN_INTENT_SQUARED = 1.0e-4f;
    // a 0.6 block with the mob air drag: the ground a speed is given for
    const float REFERENCE_FRICTION = 0.54600006f;

    const float WATER_CURRENT = 0.014f;
    const float LAVA_CURRENT = 0.0035f;
    const float LIQUID_JUMP = 0.04f;
    const float SPRINT_JUMP_PUSH = 0.2f;

    const int32_t MAX_DEPTH_STRIDER = 3;
    const float SPRINTING_WATER_DRAG = 0.9f;
    const float WATER_VERTICAL_DRAG = 0.8f;
    const float LAVA_DRAG = 0.5f;
    const float LIQUID_GRAVITY = 0.02f;
    const float LEVITATION_DRAG = 0.8f;
    const float LEVITATION_LIFT_PER_LEVEL = 0.01f;

    const float SWIM_DRAG = 0.9f;
    const float SWIM_SINK = 0.005f;
    const float FLOAT_GROUND_PROBE_DEPTH = 0.5f;

    void scaleBy(Vector3f &motion, float factor) {
        motion = Vector3f(motion.x * factor, motion.y * factor, motion.z * factor);
    }

    float frictionUnder(Level &level, const Vector3f &feet, float depth) {
        const Block *ground = blockAt(level, feet.x, feet.y - depth, feet.z);
        return ground == nullptr ? DEFAULT_BLOCK_FRICTION : ground->getFrictionFactor();
    }

    // what its boots give the mob in water, up to 1: half of it off the ground
    float depthStride(const MobActor &mob) {
        const ItemStack &boots = mob.getEquipment().getSlot(MobEquipment::FEET);
        if (boots.isAir())
            return 0.0f;
        const int32_t level = std::clamp(ItemEnchantments::getLevel(boots, EnchantmentIds::DEPTH_STRIDER), 0,
                                         MAX_DEPTH_STRIDER);
        return (float) level / (float) MAX_DEPTH_STRIDER * (mob.isOnGround() ? 1.0f : 0.5f);
    }

    bool hasSoulSpeed(const MobActor &mob) {
        const ItemStack &boots = mob.getEquipment().getSlot(MobEquipment::FEET);
        return !boots.isAir() && ItemEnchantments::getLevel(boots, EnchantmentIds::SOUL_SPEED) > 0;
    }

    // held by a liquid that drags and sinks the mob: a lava walker moves on lava as on the ground
    bool isImmersed(const MobTravel &travel) {
        return travel.mInWater || (travel.mInLava && !travel.mLavaWalking);
    }
}

MobTravel MobTravelSystem::sense(Level &level, const MobActor &mob, const PhysicsComponent &physics) {
    const Vector3f position = mob.getPosition();
    MobTravel travel;
    travel.mStart = ActorPushSystem::boundingBoxOf(mob);
    travel.mLiquid = liquidAround(level, mob);
    travel.mInWater = travel.mLiquid.water;
    travel.mInLava = !travel.mInWater && travel.mLiquid.lava && !physics.mIgnoresLava;
    travel.mLavaWalking = travel.mInLava && physics.mWalksInLava;
    travel.mGrounded = mob.isOnGround() && !physics.mFreeCamera;

    const PathNavigation &navigation = mob.getNavigation();
    float probeDepth = GROUND_PROBE_DEPTH;
    // a mount under its rider's control travels as any other mob
    if (mob.getRideControl().mSteered) {
        travel.mKind = MobTravelKind::Standard;
    } else if (physics.mFloatNavigation) {
        travel.mKind = MobTravelKind::Float;
        probeDepth = FLOAT_GROUND_PROBE_DEPTH;
    } else if (travel.mInWater && navigation.getOptions().mMode == NavigationMode::Swim && !navigation.isDone()) {
        travel.mKind = MobTravelKind::Swim;
    }
    if (travel.mGrounded)
        travel.mFriction = frictionUnder(level, position, probeDepth);
    return travel;
}

LiquidContact MobTravelSystem::liquidAround(Level &level, const MobActor &mob) {
    // the probe is made for a player: scaled by the width, with the height given in that scale
    const ActorSize size = mob.getSize();
    const float scale = size.mWidth / PLAYER_WIDTH;
    if (scale <= 0.0f)
        return LiquidBlocksFetch::at(level, mob.getPosition());
    return LiquidBlocksFetch::at(level, mob.getPosition(), false, size.mHeight / scale, scale);
}

void MobTravelSystem::beforeMove(Level &level, MobActor &mob, const PhysicsComponent &physics,
                                 const MobTravel &travel, Vector3f &motion) {
    _updateSoulSpeed(level, mob);
    _pushByLiquid(level, travel, motion);
    _jump(level, mob, physics, travel, motion);
    if (mob.getRideControl().mSteered)
        RideControlSystem::releaseJump(level, mob, travel, motion);
    _accelerate(level, mob, physics, travel, motion);
    if (travel.mKind != MobTravelKind::Standard)
        return;

    if (!isImmersed(travel) && isClimbing(level, mob, physics)) {
        mob.resetFallDistance();
        motion.y = std::max(motion.y, -CLIMB_SPEED);
    }
    if (travel.mLavaWalking)
        motion.y *= LAVA_DRAG;
}

// for the controls of this tick: kept while the mob stands still or is over air
void MobTravelSystem::_updateSoulSpeed(Level &level, MobActor &mob) {
    const ItemStack &boots = mob.getEquipment().getSlot(MobEquipment::FEET);
    if (boots.isAir()) {
        mob.setSoulSpeedBonus(0.0f);
        return;
    }
    if (!mob.getFlags().get(ActorFlag::Moving))
        return;

    const Vector3f position = mob.getPosition();
    const Block *under = blockAt(level, position.x, position.y - SUPPORT_PROBE_DEPTH, position.z);
    if (under != nullptr && under->getTypeId() != BlockTypeIds::AIR)
        mob.setSoulSpeedBonus(soulSpeedBonus(boots, *under));
}

void MobTravelSystem::_pushByLiquid(Level &level, const MobTravel &travel, Vector3f &motion) {
    if (travel.mLiquid.water || travel.mLiquid.lava) {
        // in both, the flow is the lava's
        const float current = travel.mLiquid.lava ? LAVA_CURRENT : WATER_CURRENT;
        motion.x += travel.mLiquid.flow.x * current;
        motion.y += travel.mLiquid.flow.y * current;
        motion.z += travel.mLiquid.flow.z * current;
    }
    if (travel.mLiquid.bubble)
        BubbleColumnMovementSystem::push(level, travel.mStart, motion);
}

void MobTravelSystem::_jump(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                            Vector3f &motion) {
    MobJumpComponent &jump = mob.getJump();
    if (jump.mNoJumpDelay > 0)
        --jump.mNoJumpDelay;
    if (!mob.isJumping()) {
        jump.mNoJumpDelay = 0;
        return;
    }
    if (mob.isRiding())
        return;

    const MobEffectInstance *jumpBoost = mob.getEffect(MobEffectId::JumpBoost);
    const float boost = jumpBoost == nullptr ? 0.0f : JUMP_BOOST_PER_LEVEL * (float) jumpBoost->level();
    const float power = mob.getJumpControl().getPower(mob) + boost;
    if (travel.mInWater && physics.mSwims && jump.mNoJumpDelay == 0) {
        motion.y = power;
        return;
    }
    if (travel.mInLava || (travel.mInWater && !physics.mSwims)) {
        motion.y += LIQUID_JUMP;
        return;
    }
    if (!travel.mGrounded || jump.mNoJumpDelay > 0)
        return;

    jump.mNoJumpDelay = JUMP_DELAY_TICKS;
    motion.y = std::max(motion.y, power * jumpFactor(level, mob.getPosition()));
    if (mob.getFlags().get(ActorFlag::Sprinting)) {
        const float yaw = mob.getRotation().y;
        motion.x -= mojangSinDegrees(yaw) * SPRINT_JUMP_PUSH;
        motion.z += mojangCosDegrees(yaw) * SPRINT_JUMP_PUSH;
    }
}

void MobTravelSystem::_accelerate(Level &level, MobActor &mob, const PhysicsComponent &physics,
                                  const MobTravel &travel, Vector3f &motion) {
    if (const RideControlState &ride = mob.getRideControl(); ride.mSteered) {
        moveRelative(motion, ride.mIntent, _speed(level, mob, physics, travel), mob.getRotation().y);
        return;
    }

    // the local velocity loses 2% on every tick, before it is read
    const Vector3f asked = mob.getLocalMoveVelocity();
    const Vector3f intent(asked.x * INTENT_KEEP, asked.y * INTENT_KEEP, asked.z * INTENT_KEEP);
    mob.setLocalMoveVelocity(intent.x, intent.y, intent.z);
    if (travel.mKind == MobTravelKind::Standard)
        moveRelative(motion, intent, _speed(level, mob, physics, travel), mob.getRotation().y);
}

void MobTravelSystem::moveRelative(Vector3f &motion, const Vector3f &intent, float speed, float yawDegrees) {
    const float lengthSquared = intent.x * intent.x + intent.y * intent.y + intent.z * intent.z;
    if (lengthSquared < MIN_INTENT_SQUARED)
        return;

    const float scale = speed / std::max(1.0f, std::sqrt(lengthSquared));
    const float side = intent.x * scale;
    const float forward = intent.z * scale;
    const float yaw = yawDegrees * DEGREES_TO_RADIANS;
    const float sine = std::sin(yaw);
    const float cosine = std::cos(yaw);
    motion.x += side * cosine - forward * sine;
    motion.y += intent.y * scale;
    motion.z += side * sine + forward * cosine;
}

float MobTravelSystem::groundSpeed(Level &level, const MobActor &mob) {
    const Vector3f position = mob.getPosition();
    const Block *ground = blockAt(level, position.x, position.y - GROUND_PROBE_DEPTH, position.z);
    if (ground == nullptr)
        return mob.getTravelSpeed();

    float slowdown = ground->getAccelerationFrictionMultiplier();
    if (slowdown != 1.0f && hasSoulSpeed(mob))
        slowdown = 1.0f;
    const float friction = ground->getFrictionFactor() * slowdown * AIR_FRICTION;
    if (friction == 0.0f)
        return mob.getTravelSpeed();
    const float ratio = REFERENCE_FRICTION / friction;
    return mob.getTravelSpeed() * (ratio * ratio * ratio);
}

float MobTravelSystem::_speed(Level &level, const MobActor &mob, const PhysicsComponent &physics,
                              const MobTravel &travel) {
    if (travel.mInWater)
        return physics.mUnderwaterSpeed + (mob.getTravelSpeed() - physics.mUnderwaterSpeed) * depthStride(mob);
    if (travel.mInLava)
        return physics.mLavaSpeed;
    return travel.mGrounded ? groundSpeed(level, mob) : physics.mAirSpeed;
}

bool MobTravelSystem::isClimbing(Level &level, const ServerActor &actor, const PhysicsComponent &physics) {
    if (physics.mClimbsWalls)
        return true;
    if (!physics.mClimbsLadders)
        return false;

    const Vector3f &position = actor.getPosition();
    const BlockState *state = level.peekBlockPtr((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                                                 (int32_t) std::floor(position.z));
    if (state == nullptr)
        return false;
    // a pack block climbs only with minecraft:climbable can_climb
    if (const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state->mName))
        return custom->mCanClimb;
    const Block *block = VanillaBlocks::fromIdentifier(state->mName);
    return block != nullptr && block->isClimbable();
}

void MobTravelSystem::afterMove(ServerNetworkHandler &owner, MobActor &mob, const PhysicsComponent &physics,
                                const MobTravel &travel, const BuoyancyContact &buoyancy, float gravity,
                                Vector3f &motion) {
    if (travel.mKind == MobTravelKind::Float) {
        scaleBy(motion, travel.mInWater ? WATER_VERTICAL_DRAG
                                        : travel.mInLava ? LAVA_DRAG : travel.mFriction * AIR_FRICTION);
        return;
    }
    if (travel.mKind == MobTravelKind::Swim) {
        scaleBy(motion, SWIM_DRAG);
        if (!mob.getFlags().get(ActorFlag::Moving) && mob.getTarget(owner) == nullptr)
            motion.y -= SWIM_SINK;
        return;
    }

    Level &level = owner.getLevelFor(mob);
    const bool climbs = mob.hasHorizontalCollision() && !isImmersed(travel) && isClimbing(level, mob, physics);
    if (climbs)
        motion.y = CLIMB_SPEED;

    if (buoyancy.floats()) {
        if (physics.mBuoyancy.mApplyGravity)
            motion.y -= physics.mGravity;
        motion.y = BuoyancySystem::floatVelocity(motion.y, mob.getPosition().y, mob.getBuoyancyTimer(),
                                                 physics.mBuoyancy, buoyancy, mob.getFlags().get(ActorFlag::Leashed));
    } else {
        _applyVertical(level, mob, physics, travel, climbs, gravity, motion);
    }
    _applyFriction(mob, physics, travel, motion);

    if (travel.mInWater || travel.mInLava)
        _climbOutOfLiquid(level, mob, travel, motion);
    else if (physics.mFlapsWings && !travel.mGrounded && motion.y < 0.0f)
        motion.y *= MobMovementFrictionSystem::wingFlapDrag(physics.mAirDragModifier);
    _slowOnSoftGround(level, mob, motion);
}

void MobTravelSystem::_applyVertical(Level &level, MobActor &mob, const PhysicsComponent &physics,
                                     const MobTravel &travel, bool climbs, float gravity, Vector3f &motion) {
    if (isImmersed(travel))
        motion.y *= travel.mInWater ? WATER_VERTICAL_DRAG : LAVA_DRAG;

    const MobEffectInstance *levitation = mob.getEffect(MobEffectId::Levitation);
    if (levitation != nullptr)
        motion.y = motion.y * LEVITATION_DRAG + LEVITATION_LIFT_PER_LEVEL * (float) levitation->level();
    else if (!climbs)
        motion.y -= _pull(level, mob, physics, travel, gravity, motion);

    if (!isImmersed(travel) && !climbs && !mob.discardsFriction())
        motion.y *= MobMovementFrictionSystem::verticalDrag(physics.mUniformAirDrag, physics.mHasGravity,
                                                            physics.mAirDragModifier);
}

float MobTravelSystem::_pull(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                             float gravity, const Vector3f &motion) {
    if (isImmersed(travel))
        return sinks(level, mob) ? LIQUID_GRAVITY : 0.0f;
    if (!physics.mHasGravity || (travel.mLavaWalking && !physics.mCanSink))
        return 0.0f;
    if (motion.y >= 0.0f || !mob.hasEffect(MobEffectId::SlowFalling))
        return gravity;

    mob.resetFallDistance();
    return SLOW_FALLING_GRAVITY;
}

bool MobTravelSystem::sinks(Level &level, const MobActor &mob) {
    if (mob.getNavigation().getOptions().mCanSink)
        return true;

    const Vector3f position = mob.getPosition();
    const float half = mob.getSize().mHeight * 0.5f;
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    return BlockQuery::isAirAt(level, Vector3i(x, (int32_t) std::floor(position.y + half), z))
           || BlockQuery::isAirAt(level, Vector3i(x, (int32_t) std::floor(position.y - half), z));
}

void MobTravelSystem::_applyFriction(const MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                                     Vector3f &motion) {
    if (isImmersed(travel)) {
        const bool sprinting = mob.getFlags().get(ActorFlag::Sprinting);
        float drag = travel.mInLava ? LAVA_DRAG : sprinting ? SPRINTING_WATER_DRAG : physics.mWaterDrag;
        if (travel.mInWater)
            drag += (REFERENCE_FRICTION - drag) * depthStride(mob);
        motion.x *= drag;
        motion.z *= drag;
        return;
    }
    if (travel.mLavaWalking) {
        MobMovementFrictionSystem::apply(motion,
                                         MobMovementFrictionSystem::lavaWalkFriction(physics.mFrictionModifier), false);
        return;
    }
    // a long jump keeps its speed
    if (mob.discardsFriction())
        return;
    if (physics.mEvenDrag) {
        scaleBy(motion, AIR_FRICTION);
        return;
    }
    MobMovementFrictionSystem::apply(motion,
                                     MobMovementFrictionSystem::factor(travel.mFriction, physics.mFrictionModifier,
                                                                       physics.mAirDragModifier),
                                     physics.mFreeCamera);
}

void MobTravelSystem::_climbOutOfLiquid(Level &level, const MobActor &mob, const MobTravel &travel,
                                        Vector3f &motion) {
    if (!mob.hasHorizontalCollision())
        return;

    // the box where the next move would take it, 0.6 higher than this one started
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob);
    const float lift = ClimbOutOfLiquidSystem::RISE - (box.mMinY - travel.mStart.mMinY) + motion.y;
    if (ClimbOutOfLiquidSystem::isFree(level, box.offset(motion.x, lift, motion.z), &mob))
        motion.y = ClimbOutOfLiquidSystem::SPEED;
}

// slime and honey, after gravity and drag
void MobTravelSystem::_slowOnSoftGround(Level &level, const MobActor &mob, Vector3f &motion) {
    if (!mob.isOnGround() || motion.y >= WALK_SLOWDOWN_LIMIT || mob.getFlags().get(ActorFlag::Sneaking))
        return;

    const Vector3f position = mob.getPosition();
    const Block *under = blockAt(level, position.x, position.y - SUPPORT_PROBE_DEPTH, position.z);
    if (under == nullptr || !under->getBehavior().slowsWalking())
        return;
    const float slowdown = WALK_SLOWDOWN_BASE + std::fabs(motion.y) * WALK_SLOWDOWN_PER_VELOCITY;
    motion.x *= slowdown;
    motion.z *= slowdown;
}

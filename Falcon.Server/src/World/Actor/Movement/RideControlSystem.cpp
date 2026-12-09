#include "World/Actor/Movement/RideControlSystem.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/PreMoveTravelVelocitySystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Item/ItemDurability.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/StartGameTypes.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace {
    using Id = EntityDefinitions::ComponentId;
    constexpr EntityDefinitions::FreeCameraControl DEFAULT_CAMERA_CONTROL;

    const char *const IS_SADDLED = "minecraft:is_saddled";
    const char *const IS_TAMED = "minecraft:is_tamed";
    const char *const IS_CHESTED = "minecraft:is_chested";
    const char *const BOOSTABLE = "minecraft:boostable";
    const char *const ROTATION_AXIS_ALIGNED = "minecraft:rotation_axis_aligned";
    const char *const IS_COLLIDABLE = "minecraft:is_collidable";
    const char *const BODY_ROTATION_ALWAYS_FOLLOWS_HEAD = "minecraft:body_rotation_always_follows_head";
    const char *const VERTICAL_MOVEMENT_ACTION = "minecraft:vertical_movement_action";

    const float DEGREES_TO_RADIANS = 0.017453292519943295f;
    const int32_t TICKS_PER_SECOND = 20;
    const float NORMAL_FRICTION = 0.6f;
    const float SLIPPERY_THRESHOLD = 0.05f;
    const float MOTION_EPSILON_SQUARED = 0.000025f;

    const float GROUND_ACCELERATION = 0.30f;
    const float GROUND_BRAKE = 0.45f;
    const float GROUND_SPEED_KNOB = 1.80f;
    const float GROUND_BACKWARDS_MODIFIER = 0.25f;
    const int64_t JUMP_CONTROL_GRACE_TICKS = 5;

    const float AIR_HORIZONTAL_TUNE = 0.97f;
    const float AIR_VERTICAL_TUNE = 0.60f;
    const float AIR_SPEED_KNOB = 7.0f;
    const float AIR_INPUT_EPSILON = 0.01f;
    const float MAX_PITCH = 90.0f;

    const float WATER_SPEED_KNOB = 2.40f;
    const float WATER_DASH_DRAG = 0.88f;
    const float WATER_OUT_EXTRA_GRAVITY = 0.05f;
    const float WATER_MAX_UPWARD_OUT = 0.35f;
    const float WATER_BREACH_EPSILON = 0.25f;
    const float WATER_SUBMERGED_RATIO = 0.65f;
    const float WATER_MAX_DOWNWARD = -0.10f;
    const float WATER_DASH_INPUT_BLEND = 0.35f;
    const float WATER_DASH_EPSILON_SQUARED = 0.0004f;
    const int32_t WATER_COLUMN_MARGIN = 2;


    const float MIN_JUMP_HEIGHT = 1.0f;
    const float MAX_JUMP_HEIGHT = 5.5f;
    const float MIN_JUMP_STRENGTH = 0.4f;
    const float JUMP_STRENGTH_SPAN = 0.6f;
    const int32_t JUMP_SOLVER_ITERATIONS = 30;
    const int32_t JUMP_SIMULATION_TICKS = 60;

    const float DASH_MIN_CHARGE = 0.05f;

    const float DEFAULT_BOOST_MULTIPLIER = 1.35f;
    const float DEFAULT_BOOST_SECONDS = 3.0f;

    float numberIn(const json::Value *component, const char *key, float fallback) {
        const json::Value *value = component == nullptr ? nullptr : component->get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    float clamp01(float value) {
        return std::max(0.0f, std::min(1.0f, value));
    }

    float ridingCharge(int32_t ticks) {
        // VehicleJumpInput: held past the peak, decays toward 0.8
        return ticks < 10 ? (float) ticks * 0.1f : 0.8f + 0.2f / (float) (ticks - 9);
    }

    void chargeTick(int32_t &ticks) {
        if (ticks < 0)
            ticks = 0;
        if (ticks < std::numeric_limits<int32_t>::max())
            ++ticks;
    }

    float wrapDegrees(float angle) {
        angle = std::fmod(angle, 360.0f);
        if (angle >= 180.0f)
            angle -= 360.0f;
        if (angle < -180.0f)
            angle += 360.0f;
        return angle;
    }

    float boundedAxis(float value) {
        return std::isfinite(value) ? std::max(-1.0f, std::min(1.0f, value)) : 0.0f;
    }

    void boundMovement(float &strafe, float &forward) {
        strafe = boundedAxis(strafe);
        forward = boundedAxis(forward);
        const float length = std::sqrt(strafe * strafe + forward * forward);
        if (length > 1.0f) {
            strafe /= length;
            forward /= length;
        }
    }

    void setRideFlag(ServerNetworkHandler &owner, MobActor &mob, ActorFlag flag, bool value) {
        if (mob.getFlags().get(flag) == value)
            return;

        mob.getFlags().set(flag, value);
        owner.syncActorFlags(mob);
    }

    float groundFriction(Level &level, const MobActor &mob) {
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob);
        const int32_t minX = (int32_t) std::floor(box.mMinX + 0.05f);
        const int32_t maxX = (int32_t) std::floor(box.mMaxX - 0.05f);
        const int32_t minZ = (int32_t) std::floor(box.mMinZ + 0.05f);
        const int32_t maxZ = (int32_t) std::floor(box.mMaxZ - 0.05f);
        const int32_t y = (int32_t) std::floor(box.mMinY - 0.05f);

        float best = NORMAL_FRICTION;
        for (int32_t x = minX; x <= maxX; ++x) {
            for (int32_t z = minZ; z <= maxZ; ++z) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr)
                    continue;

                const float friction = Block(*state).getFrictionFactor();
                if (std::isfinite(friction) && friction > best)
                    best = friction;
            }
        }
        return best;
    }

    float slipperinessOf(float friction) {
        if (friction <= NORMAL_FRICTION)
            return 0.0f;
        return clamp01((friction - NORMAL_FRICTION) / (1.0f - NORMAL_FRICTION));
    }

    float surfaceSpeedFactor(float friction) {
        if (friction <= NORMAL_FRICTION + SLIPPERY_THRESHOLD)
            return 1.0f;
        return 1.0f + slipperinessOf(friction) * 0.85f;
    }

    float brakeFactor(float friction) {
        if (friction <= NORMAL_FRICTION)
            return GROUND_BRAKE;

        const float brake = 0.018f - slipperinessOf(friction) * 0.014f;
        return std::max(0.004f, std::min(GROUND_BRAKE, brake));
    }

    bool touchesWater(Level &level, const MobActor &mob) {
        return LiquidBlocksFetch::at(level, mob.getPosition()).water;
    }

    bool topWaterY(Level &level, const MobActor &mob, int32_t &topY) {
        const Vector3f position = mob.getPosition();
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t z = (int32_t) std::floor(position.z);
        const int32_t minY = (int32_t) std::floor(position.y) - WATER_COLUMN_MARGIN;
        const int32_t maxY = (int32_t) std::floor(position.y + mob.getSize().mHeight) + WATER_COLUMN_MARGIN;

        for (int32_t y = maxY; y >= minY; --y) {
            const BlockState *state = level.peekBlockPtr(x, y, z);
            if (state != nullptr && LiquidView(*state).isWater()) {
                topY = y;
                return true;
            }
        }
        return false;
    }

    bool inWaterForDash(Level &level, const MobActor &mob) {
        int32_t topY = 0;
        return touchesWater(level, mob) || topWaterY(level, mob, topY);
    }

    float jumpFactor(Level &level, const MobActor &mob) {
        const Vector3f position = mob.getPosition();
        for (const float depth: {0.0f, 0.5f}) {
            const BlockState *state = level.peekBlockPtr((int32_t) std::floor(position.x),
                                                         (int32_t) std::floor(position.y - depth),
                                                         (int32_t) std::floor(position.z));
            const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
            if (block != nullptr && block->getJumpFactor() != 1.0f)
                return block->getJumpFactor();
        }
        return 1.0f;
    }

    float simulateJumpHeight(float motionY, float gravity) {
        float y = 0.0f;
        float maxY = 0.0f;
        for (int32_t tick = 0; tick < JUMP_SIMULATION_TICKS; ++tick) {
            motionY = (motionY - gravity) * PreMoveTravelVelocitySystem::AIR_FRICTION;
            y += motionY;
            if (y > maxY)
                maxY = y;
            if (motionY < 0.0f && y < maxY - 0.01f)
                break;
        }
        return maxY;
    }

    float solveJumpMotion(float height, float gravity) {
        float low = 0.05f;
        float high = 2.0f;
        while (simulateJumpHeight(high, gravity) < height && high < 10.0f)
            high *= 1.5f;

        for (int32_t iteration = 0; iteration < JUMP_SOLVER_ITERATIONS; ++iteration) {
            const float middle = (low + high) * 0.5f;
            if (simulateJumpHeight(middle, gravity) >= height)
                high = middle;
            else
                low = middle;
        }
        return high;
    }

    std::string itemIdentifier(const std::string &name) {
        return LegacyItemMapper::getInstance().resolve(name, 0);
    }

    MobActor *controlledMount(ServerNetworkHandler &owner, const ServerPlayer &player) {
        auto *vehicle = RideSystem::resolve(owner, player.getVehicleId());
        if (vehicle == nullptr)
            return nullptr;

        const auto entity = std::as_const(*vehicle).getLevelEntity();
        const bool isMob = entity.registry() != nullptr ? entity.all_of<MobFlagComponent>()
                                                        : vehicle->hasTypeFlag(ActorTypeFlag::MobFlagComponent);
        if (!isMob)
            return nullptr;

        auto *mount = static_cast<MobActor *>(vehicle);
        return RideControlSystem::isControlledBy(*mount, player) ? mount : nullptr;
    }
}

RideControlType RideControlSystem::controlTypeOf(const MobActor &mob) {
    if (mob._component(Id::ItemControllable) != nullptr)
        return RideControlType::Item;

    if (mob._component(Id::InputGroundControlled) != nullptr)
        return RideControlType::Ground;

    if (mob._component(Id::FreeCameraControlled) != nullptr)
        return mob._component(Id::UnderwaterMovement) != nullptr ? RideControlType::Water : RideControlType::Air;

    return RideControlType::None;
}

bool RideControlSystem::isControlledBy(const MobActor &mob, const ServerPlayer &player) {
    const std::vector<int64_t> &passengers = mob.getPassengers();
    return !passengers.empty() && passengers.front() == player.getUniqueId();
}

ServerPlayer *RideControlSystem::controllerOf(ServerNetworkHandler &owner, const MobActor &mob) {
    const std::vector<int64_t> &passengers = mob.getPassengers();
    if (passengers.empty())
        return nullptr;

    auto *rider = RideSystem::resolve(owner, passengers.front());
    if (rider == nullptr)
        return nullptr;

    const auto entity = std::as_const(*rider).getLevelEntity();
    const bool isPlayer = entity.registry() != nullptr ? entity.all_of<PlayerComponent>()
                                                       : rider->hasTypeFlag(ActorTypeFlag::PlayerComponent);
    return isPlayer ? static_cast<ServerPlayer *>(rider) : nullptr;
}

void RideControlSystem::receiveInput(ServerNetworkHandler &owner, ServerPlayer &player,
                                     const PlayerAuthInputPacket &packet) {
    MobActor *mob = controlledMount(owner, player);
    if (mob == nullptr)
        return;

    const auto has = [&packet](PlayerAuthInputData flag) { return packet.hasInputFlag((int32_t) flag); };

    RiderInput &input = mob->getRideControl().mInput;
    input.mStrafe = packet.mMotionX;
    input.mForward = packet.mMotionY;
    input.mRawStrafe = packet.mRawMoveVectorX;
    input.mRawForward = packet.mRawMoveVectorY;
    boundMovement(input.mStrafe, input.mForward);
    boundMovement(input.mRawStrafe, input.mRawForward);
    input.mPitch = std::isfinite(packet.mInteractRotationX)
                           ? std::max(-90.0f, std::min(90.0f, packet.mInteractRotationX))
                           : 0.0f;
    input.mYaw = std::isfinite(packet.mInteractRotationY) ? wrapDegrees(packet.mInteractRotationY) : 0.0f;
    input.mJumpHeld = has(PlayerAuthInputData::WantUp) || has(PlayerAuthInputData::JumpDown)
                      || has(PlayerAuthInputData::Jumping) || has(PlayerAuthInputData::StartJumping);
    input.mSprinting = !has(PlayerAuthInputData::StopSprinting)
                       && (has(PlayerAuthInputData::SprintDown) || has(PlayerAuthInputData::Sprinting)
                           || has(PlayerAuthInputData::StartSprinting));
    input.mReceived = true;
}

bool RideControlSystem::tick(ServerNetworkHandler &owner, MobActor &mob) {
    _tickCooldowns(owner, mob);

    const RideControlType type = controlTypeOf(mob);
    if (type == RideControlType::None)
        return false;

    const ServerPlayer *rider = controllerOf(owner, mob);
    if (rider == nullptr)
        return false;

    if (type == RideControlType::Item && !_holdsControlItem(mob, *rider))
        return false;

    _applyInput(owner, mob, type);
    return true;
}

MobActor *RideControlSystem::catchupMount(ServerNetworkHandler &owner, const ServerPlayer &player) {
    if (!player.isSpawned() || !player.isAlive() || player.isDead() || player.isSpectator()
        || player.isAwaitingDimensionAck())
        return nullptr;

    auto *mob = controlledMount(owner, player);
    if (mob == nullptr || !mob->isAlive() || mob->isExpired() || mob->isRiding() || mob->isProjectile()
        || mob->isDrawnByPlugin() || controllerOf(owner, *mob) != &player)
        return nullptr;

    // These actors have specialized movement outside the ordinary mob travel phases.
    const std::string_view kind = mob->getIdentifier();
    if (kind == "minecraft:ender_dragon" || kind == "minecraft:shulker" || kind == "minecraft:wither")
        return nullptr;

    const auto playerEntity = player.getLevelEntity();
    const auto mountEntity = std::as_const(*mob).getLevelEntity();
    if (!playerEntity || !mountEntity || playerEntity.registry() != mountEntity.registry()
        || !player.sharesLevelWith(*mob) || playerEntity.registry() != &owner.getLevelFor(player).getActorRegistry())
        return nullptr;

    const auto type = controlTypeOf(*mob);
    return type != RideControlType::None && (type != RideControlType::Item || _holdsControlItem(*mob, player))
                   ? mob : nullptr;
}

bool RideControlSystem::tickMovementCatchup(ServerNetworkHandler &owner, MobActor &mob,
                                            const ServerPlayer &expectedRider) {
    if (catchupMount(owner, expectedRider) != &mob || !mob.getRideControl().mInput.mReceived)
        return false;

    const int64_t mountId = mob.getUniqueId();
    const int64_t riderId = expectedRider.getUniqueId();
    const auto mountEntity = mob.getLevelEntity();
    const auto riderEntity = expectedRider.getLevelEntity();
    const DimensionType dimension = mob.getDimension();
    const auto stillMounted = [&] {
        return owner.getActor(mountId) == &mob && RideSystem::resolve(owner, riderId) == &expectedRider
               && mob.getLevelEntity() == mountEntity && expectedRider.getLevelEntity() == riderEntity
               && mob.getDimension() == dimension && catchupMount(owner, expectedRider) == &mob;
    };

    // Use the ordinary input rules without advancing world-tick timers.
    _applyInput(owner, mob, controlTypeOf(mob));
    if (!stillMounted())
        return false;

    ActorMovementSystem::_travel(owner, mob, false);
    if (!stillMounted())
        return false;

    RideSystem::syncPassengerPositions(owner, mob);
    if (stillMounted() && mob.needsMovementSync() && owner.broadcastActorMove(mob) && stillMounted())
        mob.markMovementSynced();
    return true;
}

void RideControlSystem::_applyInput(ServerNetworkHandler &owner, MobActor &mob, RideControlType type) {
    // A missing input neither charges nor releases a jump.
    RiderInput &input = mob.getRideControl().mInput;
    if (!input.mReceived)
        return;
    input.mReceived = false;

    switch (type) {
        case RideControlType::Ground:
            if (!_handleJumpOrDash(owner, mob, type))
                _tickGround(owner, mob);
            break;
        case RideControlType::Water:
            if (!_handleJumpOrDash(owner, mob, type))
                _tickWater(owner, mob);
            break;
        case RideControlType::Air:
            _tickAir(mob);
            break;
        case RideControlType::Item:
            _tickItem(mob);
            break;
        case RideControlType::None:
            break;
    }
}

bool RideControlSystem::_holdsControlItem(const MobActor &mob, const ServerPlayer &player) {
    const auto *settings = mob._fields<EntityDefinitions::ItemControllable>(
            EntityDefinitions::ComponentId::ItemControllable);
    return settings != nullptr && settings->mControlItems.contains(player.getInventory().getItemInHand());
}

void RideControlSystem::_tickCooldowns(ServerNetworkHandler &owner, MobActor &mob) {
    RideControlState &state = mob.getRideControl();
    const int64_t now = owner.getCurrentTick();

    if (state.mDashCooldownEndTick != -1 && now >= state.mDashCooldownEndTick) {
        state.mDashCooldownEndTick = -1;
        setRideFlag(owner, mob, ActorFlag::HasDashCooldown, false);
    }

    if (state.mRearingTicks > 0 && --state.mRearingTicks == 0)
        setRideFlag(owner, mob, ActorFlag::Rearing, false);

    if (state.mJumpTick != -1 && mob.isOnGround() && now - state.mJumpTick > JUMP_CONTROL_GRACE_TICKS) {
        state.mJumpTick = -1;
        if (state.mRearingTicks == 0)
            setRideFlag(owner, mob, ActorFlag::Rearing, false);
    }

    if (state.mBoostTicks > 0)
        state.mBoostTicks--;
}

bool RideControlSystem::_handleJumpOrDash(ServerNetworkHandler &owner, MobActor &mob, RideControlType type) {
    RideControlState &state = mob.getRideControl();
    const bool jumpHeld = state.mInput.mJumpHeld;
    Level &level = owner.getLevelFor(mob);

    if (mob._component(Id::CanPowerJump) != nullptr) {
        if (jumpHeld) {
            if (!mob.isOnGround())
                return false;

            chargeTick(state.mJumpChargeTicks);
            return true;
        }

        if (state.mJumpChargeTicks == -1)
            return false;

        const int32_t chargeTicks = state.mJumpChargeTicks;
        state.mJumpChargeTicks = -1;
        if (!mob.isOnGround())
            return false;

        const float charge = ridingCharge(chargeTicks);
        const float strength = clamp01((mob.getJumpStrength() - MIN_JUMP_STRENGTH) / JUMP_STRENGTH_SPAN);
        const float height = MIN_JUMP_HEIGHT + (MAX_JUMP_HEIGHT - MIN_JUMP_HEIGHT) * strength;
        const float lift = solveJumpMotion(height, mob.getPhysics().mGravity) * charge;

        const Vector3f motion = mob.getMotion();
        mob.setMotion(Vector3f(motion.x, lift, motion.z));
        state.mJumpTick = owner.getCurrentTick();
        setRideFlag(owner, mob, ActorFlag::Rearing, true);
        return true;
    }

    const auto *dash = mob._fields<EntityDefinitions::DashAction>(Id::DashAction);
    if (dash == nullptr)
        return false;

    if (jumpHeld) {
        if (state.mDashCooldownEndTick != -1)
            return false;
        if (type == RideControlType::Ground && !mob.isOnGround())
            return false;

        if (state.mDashChargeTicks == -1) {
            state.mDashChargeTicks = 0;
            if (type == RideControlType::Water)
                state.mWaterDashStartedInWater = inWaterForDash(level, mob);
        }
        chargeTick(state.mDashChargeTicks);
        return true;
    }

    if (state.mDashChargeTicks == -1)
        return false;

    const float charge = ridingCharge(state.mDashChargeTicks);
    state.mDashChargeTicks = -1;

    if (type == RideControlType::Water) {
        const bool allowed = state.mWaterDashStartedInWater || inWaterForDash(level, mob);
        state.mWaterDashStartedInWater = false;
        if (!allowed)
            return true;

        if (!dash->mCanDashUnderwater && touchesWater(level, mob))
            return true;
    }

    return _tryDash(owner, mob, type, charge);
}

bool RideControlSystem::_tryDash(ServerNetworkHandler &owner, MobActor &mob, RideControlType type, float charge) {
    const auto *dash = mob._fields<EntityDefinitions::DashAction>(Id::DashAction);
    RideControlState &state = mob.getRideControl();
    if (dash == nullptr || state.mDashCooldownEndTick != -1 || (type == RideControlType::Ground && !mob.isOnGround()))
        return false;

    Level &level = owner.getLevelFor(mob);
    if (touchesWater(level, mob) && !dash->mCanDashUnderwater)
        return false;

    charge = clamp01(charge);
    if (charge < DASH_MIN_CHARGE)
        return false;

    using Direction = EntityDefinitions::DashAction::Direction;
    const bool entityDirection = dash->mDirection == Direction::Entity;
    const float yaw = (entityDirection ? mob.getRotation().y : state.mInput.mYaw) * DEGREES_TO_RADIANS;
    const float pitch = (dash->mDirection == Direction::Passenger ? state.mInput.mPitch : 0.0f) * DEGREES_TO_RADIANS;

    // DashActionSystem scales the impulse linearly
    const float horizontal = charge * dash->mHorizontalMomentum * mob.getMovementSpeed()
                             * mob.getMovementSpeedMultiplier();
    const MobEffectInstance *jumpBoost = mob.getEffect(MobEffectId::JumpBoost);
    const float boost = jumpBoost == nullptr ? 0.0f : (float) jumpBoost->level() * 0.1f;
    const float verticalImpulse = charge * dash->mVerticalMomentum * (1.0f + boost) * jumpFactor(level, mob);
    // passenger direction rotates both the forward and upward parts
    const float vertical = -std::sin(pitch) * horizontal + std::cos(pitch) * verticalImpulse;
    const float x = -std::sin(yaw) * (std::cos(pitch) * horizontal + std::sin(pitch) * verticalImpulse);
    const float z = std::cos(yaw) * (std::cos(pitch) * horizontal + std::sin(pitch) * verticalImpulse);

    const Vector3f motion = mob.getMotion();
    mob.setMotion(Vector3f(motion.x + x, motion.y + vertical, motion.z + z));

    const int32_t ticks = (int32_t) std::ceil(dash->mCooldownSeconds * (float) TICKS_PER_SECOND);
    if (ticks > 0) {
        state.mDashCooldownEndTick = owner.getCurrentTick() + ticks;
        setRideFlag(owner, mob, ActorFlag::HasDashCooldown, true);
    }
    return true;
}

void RideControlSystem::_tickGround(ServerNetworkHandler &owner, MobActor &mob) {
    RideControlState &state = mob.getRideControl();
    const RiderInput &input = state.mInput;
    Level &level = owner.getLevelFor(mob);

    const float friction = groundFriction(level, mob);
    const bool slippery = !touchesWater(level, mob) && friction > NORMAL_FRICTION + SLIPPERY_THRESHOLD;
    const float slipperiness = slipperinessOf(friction);

    Vector3f motion = mob.getMotion();
    if (slippery) {
        if (!state.mWasOnSlipperyGround) {
            state.mSlipperyEntrySpeed = std::sqrt(motion.x * motion.x + motion.z * motion.z);
            state.mSlipperyGraceTicks = 16;
        } else if (state.mSlipperyGraceTicks > 0) {
            state.mSlipperyGraceTicks--;
        }
        state.mWasOnSlipperyGround = true;
    } else {
        state.mWasOnSlipperyGround = false;
        state.mSlipperyGraceTicks = 0;
        state.mSlipperyEntrySpeed = 0.0f;
    }

    Vector3f rotation = mob.getRotation();
    rotation.x = input.mPitch * 0.5f;
    rotation.y = input.mYaw;
    rotation.z = input.mYaw;
    mob.setRotation(rotation);

    const bool jumpGrace = state.mJumpTick != -1
                           && owner.getCurrentTick() - state.mJumpTick <= JUMP_CONTROL_GRACE_TICKS;
    if (!mob.isOnGround() && !jumpGrace)
        return;

    const float inX = input.mStrafe * 0.5f;
    const float inY = input.mForward < 0.0f ? input.mForward * GROUND_BACKWARDS_MODIFIER : input.mForward;
    const float magnitude = std::sqrt(inX * inX + inY * inY);

    if (magnitude <= 0.0f) {
        if (slippery)
            return;

        const float brake = brakeFactor(friction);
        float newX = motion.x * (1.0f - brake);
        float newZ = motion.z * (1.0f - brake);
        if (newX * newX + newZ * newZ < MOTION_EPSILON_SQUARED) {
            newX = 0.0f;
            newZ = 0.0f;
        }
        mob.setMotion(Vector3f(newX, motion.y, newZ));
        return;
    }

    const float dirX = inX / magnitude;
    const float dirY = inY / magnitude;
    const float yaw = input.mYaw * DEGREES_TO_RADIANS;
    const float wishX = -std::sin(yaw) * dirY + std::cos(yaw) * dirX;
    const float wishZ = std::cos(yaw) * dirY + std::sin(yaw) * dirX;

    const float strength = std::min(magnitude, 1.0f);

    float maxSpeed = mob.getMovementSpeed();
    if (input.mSprinting)
        maxSpeed *= mob.getRideSprintMultiplier();
    const float cap = maxSpeed * surfaceSpeedFactor(friction) / GROUND_SPEED_KNOB;

    if (slippery) {
        _applySlipperyLookInput(mob, wishX, wishZ, strength, cap, slipperiness);
        return;
    }

    float newX = motion.x + (wishX * cap * strength - motion.x) * GROUND_ACCELERATION;
    float newZ = motion.z + (wishZ * cap * strength - motion.z) * GROUND_ACCELERATION;
    const float speedSquared = newX * newX + newZ * newZ;
    if (speedSquared > cap * cap) {
        const float scale = cap / std::sqrt(speedSquared);
        newX *= scale;
        newZ *= scale;
    }
    mob.setMotion(Vector3f(newX, motion.y, newZ));
}

void RideControlSystem::_applySlipperyLookInput(MobActor &mob, float wishX, float wishZ, float strength, float cap,
                                                float slipperiness) {
    const Vector3f motion = mob.getMotion();
    const float speedSquared = motion.x * motion.x + motion.z * motion.z;
    if (speedSquared < MOTION_EPSILON_SQUARED) {
        _applySlipperyImpulse(mob, wishX, wishZ, strength, cap, 1.0f, slipperiness);
        return;
    }

    const float speed = std::sqrt(speedSquared);
    const float moveX = motion.x / speed;
    const float moveZ = motion.z / speed;
    const float sideX = -moveZ;
    const float sideZ = moveX;
    const float forwardDot = wishX * moveX + wishZ * moveZ;
    const float sideDot = wishX * sideX + wishZ * sideZ;
    const float speedRatio = cap <= 0.0f ? 1.0f : clamp01(speed / cap);

    float forwardControl = forwardDot;
    if (forwardDot < 0.0f) {
        float reverseAuthority = (0.10f - slipperiness * 0.06f) * (1.0f - speedRatio * 0.65f);
        reverseAuthority = std::max(0.015f, reverseAuthority);
        forwardControl = forwardDot * reverseAuthority;
    }

    float sideAuthority = std::max(0.10f, 0.38f - slipperiness * 0.22f);
    if (cap > 0.0f && speed / cap > 1.0f)
        sideAuthority *= 0.55f;

    float mergedX = moveX * forwardControl + sideX * sideDot * sideAuthority;
    float mergedZ = moveZ * forwardControl + sideZ * sideDot * sideAuthority;
    const float mergedLength = std::sqrt(mergedX * mergedX + mergedZ * mergedZ);
    if (mergedLength < 0.000001f)
        return;

    mergedX /= mergedLength;
    mergedZ /= mergedLength;
    const float controlScale = clamp01(std::fabs(forwardControl) + std::fabs(sideDot) * sideAuthority);
    _applySlipperyImpulse(mob, mergedX, mergedZ, strength, cap, controlScale, slipperiness);
}

void RideControlSystem::_applySlipperyImpulse(MobActor &mob, float wishX, float wishZ, float strength, float cap,
                                              float controlScale, float slipperiness) {
    const RideControlState &state = mob.getRideControl();
    const Vector3f motion = mob.getMotion();
    const float speed = std::sqrt(motion.x * motion.x + motion.z * motion.z);
    const float speedRatio = cap <= 0.0f ? 0.0f : clamp01(speed / cap);
    const float traction = std::max(0.035f, 0.20f - slipperiness * 0.145f);
    const float lowSpeedLimiter = 0.14f + speedRatio * 0.86f;

    float impulse = cap * 0.075f * strength * traction * controlScale * lowSpeedLimiter;
    if (speed > cap)
        impulse *= 0.22f;

    float newX = motion.x + wishX * impulse;
    float newZ = motion.z + wishZ * impulse;
    const float newSpeed = std::sqrt(newX * newX + newZ * newZ);

    float maxSlideSpeed = cap * (1.50f + slipperiness * 0.65f);
    if (state.mSlipperyGraceTicks > 0 && state.mSlipperyEntrySpeed > maxSlideSpeed)
        maxSlideSpeed = state.mSlipperyEntrySpeed;

    const float gain = speed < cap * 0.35f ? 0.014f : 0.0035f;
    const float allowedSpeed = std::min(maxSlideSpeed, std::max(speed, speed + cap * gain * strength * controlScale));
    if (newSpeed > allowedSpeed && newSpeed > 0.000001f) {
        const float scale = allowedSpeed / newSpeed;
        newX *= scale;
        newZ *= scale;
    }
    mob.setMotion(Vector3f(newX, motion.y, newZ));
}

void RideControlSystem::_applyAirRotation(MobActor &mob, float targetYaw) {
    Vector3f rotation = mob.getRotation();
    // VehicleAirControlledMoveSystem follows the latest target
    const float delta = wrapDegrees(targetYaw - rotation.y);
    const float factor = std::max((45.0f - std::min(std::fabs(delta), 45.0f)) / 90.0f, 0.18f);
    rotation.x = mob.getRideControl().mInput.mPitch * 0.5f;
    rotation.y += delta * factor * 0.7f;
    rotation.z = rotation.y;
    mob.setRotation(rotation);
}

void RideControlSystem::_tickAir(MobActor &mob) {
    const RiderInput &input = mob.getRideControl().mInput;
    _applyAirRotation(mob, input.mYaw);

    const auto *camera = mob._fields<EntityDefinitions::FreeCameraControl>(Id::FreeCameraControlled);
    const auto &control = camera == nullptr ? DEFAULT_CAMERA_CONTROL : *camera;
    float forward = input.mRawForward;
    float strafe = input.mRawStrafe * control.mStrafeModifier;
    if (forward < 0.0f)
        forward *= control.mBackwardsModifier;

    const auto *flying = mob._fields<EntityDefinitions::NumericValue>(Id::FlyingSpeed);
    float speed = (flying == nullptr ? 0.0f : flying->mValue.value_or(0.0f)) * AIR_SPEED_KNOB;
    if (input.mSprinting)
        speed *= mob.getRideSprintMultiplier();

    if (std::fabs(forward) < AIR_INPUT_EPSILON && std::fabs(strafe) < AIR_INPUT_EPSILON && !input.mJumpHeld) {
        mob.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        return;
    }

    const float yaw = mob.getRotation().y * DEGREES_TO_RADIANS;
    const float pitch = std::max(-MAX_PITCH, std::min(MAX_PITCH, input.mPitch)) * DEGREES_TO_RADIANS;
    const float dx = (-std::sin(yaw) * std::cos(pitch) * forward + std::cos(yaw) * strafe) * speed
                     * AIR_HORIZONTAL_TUNE;
    const float dz = (std::cos(yaw) * std::cos(pitch) * forward + std::sin(yaw) * strafe) * speed * AIR_HORIZONTAL_TUNE;
    const float dy = input.mJumpHeld ? speed * AIR_VERTICAL_TUNE
                                     : -std::sin(pitch) * forward * speed * AIR_VERTICAL_TUNE;
    mob.setMotion(Vector3f(dx, dy, dz));
}

void RideControlSystem::_tickWater(ServerNetworkHandler &owner, MobActor &mob) {
    const RideControlState &state = mob.getRideControl();
    const RiderInput &input = state.mInput;
    Level &level = owner.getLevelFor(mob);

    Vector3f rotation = mob.getRotation();
    rotation.x = input.mPitch * 0.5f;
    rotation.y = input.mYaw;
    rotation.z = input.mYaw;
    mob.setRotation(rotation);

    const Vector3f position = mob.getPosition();
    const float height = mob.getSize().mHeight;
    int32_t topY = 0;
    const bool hasSurface = topWaterY(level, mob, topY);
    const float surfaceY = (float) topY + 1.0f;
    const bool inWaterColumn = touchesWater(level, mob)
                               || (hasSurface && position.y <= surfaceY + WATER_BREACH_EPSILON);

    const auto *camera = mob._fields<EntityDefinitions::FreeCameraControl>(Id::FreeCameraControlled);
    const auto &control = camera == nullptr ? DEFAULT_CAMERA_CONTROL : *camera;
    float forward = input.mRawForward;
    const float strafe = input.mRawStrafe * control.mStrafeModifier;
    if (forward < 0.0f)
        forward *= control.mBackwardsModifier;

    const auto *underwater = mob._fields<EntityDefinitions::NumericValue>(Id::UnderwaterMovement);
    float speed = (underwater == nullptr ? 0.0f : underwater->mValue.value_or(0.0f)) * WATER_SPEED_KNOB;
    if (input.mSprinting)
        speed *= mob.getRideSprintMultiplier();

    Vector3f motion = mob.getMotion();
    const bool moving = std::fabs(forward) >= AIR_INPUT_EPSILON || std::fabs(strafe) >= AIR_INPUT_EPSILON;
    const float motionSquared = motion.x * motion.x + motion.y * motion.y + motion.z * motion.z;
    const bool dashing = state.mDashChargeTicks != -1
                         || (state.mDashCooldownEndTick != -1 && motionSquared > WATER_DASH_EPSILON_SQUARED);

    if (!moving && inWaterColumn && !dashing) {
        mob.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        return;
    }

    if (!moving && dashing) {
        if (inWaterColumn) {
            motion.x *= WATER_DASH_DRAG;
            motion.z *= WATER_DASH_DRAG;
        } else {
            motion.y = std::min(motion.y, WATER_MAX_UPWARD_OUT) - WATER_OUT_EXTRA_GRAVITY;
        }
        mob.setMotion(motion);
        return;
    }

    const float yaw = input.mYaw * DEGREES_TO_RADIANS;
    const float pitch = std::max(-MAX_PITCH, std::min(MAX_PITCH, input.mPitch)) * DEGREES_TO_RADIANS;
    float desiredX = (-std::sin(yaw) * std::cos(pitch) * forward + std::cos(yaw) * strafe) * speed
                     * AIR_HORIZONTAL_TUNE;
    float desiredZ = (std::cos(yaw) * std::cos(pitch) * forward + std::sin(yaw) * strafe) * speed * AIR_HORIZONTAL_TUNE;
    float desiredY = -std::sin(pitch) * forward * speed * AIR_VERTICAL_TUNE;

    if (inWaterColumn && hasSurface) {
        const float maxFeetY = surfaceY - height * WATER_SUBMERGED_RATIO;
        if (position.y >= maxFeetY) {
            desiredY = std::min(desiredY, 0.0f);
            if (motion.y > 0.0f && !dashing)
                motion.y = 0.0f;
        } else if (desiredY > 0.0f) {
            desiredY = std::min(desiredY, std::max(0.0f, maxFeetY - position.y));
        }
    } else if (!inWaterColumn && desiredY > 0.0f) {
        desiredY = 0.0f;
    }

    if (!inWaterColumn) {
        motion.y = std::min(motion.y, WATER_MAX_UPWARD_OUT);
        if (dashing)
            motion.y -= WATER_OUT_EXTRA_GRAVITY;
        else
            desiredY -= WATER_OUT_EXTRA_GRAVITY;
    } else {
        motion.y = std::max(motion.y, WATER_MAX_DOWNWARD);
    }

    if (dashing) {
        desiredX = motion.x + (desiredX - motion.x) * WATER_DASH_INPUT_BLEND;
        desiredZ = motion.z + (desiredZ - motion.z) * WATER_DASH_INPUT_BLEND;
        desiredY = motion.y;
    }

    mob.setMotion(Vector3f(desiredX, desiredY, desiredZ));
}

void RideControlSystem::_tickItem(MobActor &mob) {
    const RideControlState &state = mob.getRideControl();
    const float yawDegrees = state.mInput.mYaw;

    Vector3f rotation = mob.getRotation();
    rotation.y = yawDegrees;
    rotation.z = yawDegrees;
    mob.setRotation(rotation);

    if (!mob.isOnGround())
        return;

    const auto *controlled = mob._fields<EntityDefinitions::ControlledByPlayer>(Id::ControlledByPlayer);
    float speed = mob.getMovementSpeed() * (controlled == nullptr ? 1.0f : controlled->mMountSpeedMultiplier);
    if (state.mBoostTicks > 0)
        speed *= state.mBoostMultiplier;

    const float cap = speed / GROUND_SPEED_KNOB;
    const float yaw = yawDegrees * DEGREES_TO_RADIANS;
    const Vector3f motion = mob.getMotion();
    const float newX = motion.x + (-std::sin(yaw) * cap - motion.x) * GROUND_ACCELERATION;
    const float newZ = motion.z + (std::cos(yaw) * cap - motion.z) * GROUND_ACCELERATION;
    mob.setMotion(Vector3f(newX, motion.y, newZ));
}

bool RideControlSystem::tryBoost(ServerNetworkHandler &owner, ServerPlayer &player) {
    MobActor *mob = controlledMount(owner, player);
    if (mob == nullptr)
        return false;

    const json::Value *boostable = mob->getComponent(BOOSTABLE);
    const json::Value *items = boostable == nullptr ? nullptr : boostable->get("boost_items");
    if (items == nullptr || !items->isArray())
        return false;

    RideControlState &state = mob->getRideControl();
    PlayerInventory &inventory = player.getInventory();
    ItemStack held = inventory.getItemInHand();

    for (const std::unique_ptr<json::Value> &entry: items->mArray) {
        if (!BehaviorItems(entry.get()).contains(held))
            continue;

        if (state.mBoostTicks > 0)
            return true;

        state.mBoostMultiplier = numberIn(boostable, "speed_multiplier", DEFAULT_BOOST_MULTIPLIER);
        state.mBoostTicks = (int32_t) std::lround(numberIn(boostable, "duration", DEFAULT_BOOST_SECONDS)
                                                  * (float) TICKS_PER_SECOND);

        if (player.isCreative())
            return true;

        ItemDurability::apply(&player, held, (int32_t) numberIn(entry.get(), "damage", 1.0f));
        const json::Value *replacement = entry->get("replace_item");
        if (held.isAir() && replacement != nullptr)
            held = owner.createItemStack(itemIdentifier(replacement->string()), 1);

        inventory.setItemInHand(std::move(held));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
        return true;
    }
    return false;
}

void RideControlSystem::syncFlags(ServerNetworkHandler &owner, MobActor &mob) {
    const RideControlType type = controlTypeOf(mob);
    const bool ground = type == RideControlType::Ground;
    const bool air = type == RideControlType::Air;
    const bool water = type == RideControlType::Water;

    setRideFlag(owner, mob, ActorFlag::Tamed, mob.isTamed() || mob.getComponent(IS_TAMED) != nullptr);
    setRideFlag(owner, mob, ActorFlag::Saddled, mob.getComponent(IS_SADDLED) != nullptr);
    setRideFlag(owner, mob, ActorFlag::Chested, mob.getComponent(IS_CHESTED) != nullptr);
    setRideFlag(owner, mob, ActorFlag::CanPowerJump, mob._component(Id::CanPowerJump) != nullptr);
    setRideFlag(owner, mob, ActorFlag::CanDash, mob._component(Id::DashAction) != nullptr);
    setRideFlag(owner, mob, ActorFlag::RotationAxisAligned, mob.getComponent(ROTATION_AXIS_ALIGNED) != nullptr);
    setRideFlag(owner, mob, ActorFlag::Collidable, mob.getComponent(IS_COLLIDABLE) != nullptr);
    setRideFlag(owner, mob, ActorFlag::WasdControlled, ground);
    setRideFlag(owner, mob, ActorFlag::WasdFreeCameraControlled, air || water);
    setRideFlag(owner, mob, ActorFlag::DoesServerAuthOnlyDismount, air);
    setRideFlag(owner, mob, ActorFlag::CanUseVerticalMovementAction,
                air && mob.getComponent(VERTICAL_MOVEMENT_ACTION) != nullptr);
    setRideFlag(owner, mob, ActorFlag::BodyRotationAlwaysFollowsHead,
                air || water || mob.getComponent(BODY_ROTATION_ALWAYS_FOLLOWS_HEAD) != nullptr);
}

void RideControlSystem::reset(MobActor &mob) {
    RideControlState &state = mob.getRideControl();
    const int64_t dashCooldownEnd = state.mDashCooldownEndTick;
    const int32_t boostTicks = state.mBoostTicks;
    const float boostMultiplier = state.mBoostMultiplier;

    state = RideControlState();
    state.mDashCooldownEndTick = dashCooldownEnd;
    state.mBoostTicks = boostTicks;
    state.mBoostMultiplier = boostMultiplier;
}

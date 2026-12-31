#include "World/Actor/Movement/RideControlSystem.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/BoostableComponent.h"
#include "World/Actor/Component/DashCooldownTimerComponent.h"
#include "World/Actor/Component/HorseStandCounterComponent.h"
#include "World/Actor/Component/JumpPendingScaleComponent.h"
#include "World/Actor/Component/JumpRidingScaleComponent.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemDurability.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Level/Level.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/StartGameTypes.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace {
    using Id = EntityDefinitions::ComponentId;
    constexpr EntityDefinitions::FreeCameraControl DEFAULT_CAMERA_CONTROL;
    constexpr EntityDefinitions::ControlledByPlayer DEFAULT_PLAYER_CONTROL;

    const char *const IS_SADDLED = "minecraft:is_saddled";
    const char *const IS_TAMED = "minecraft:is_tamed";
    const char *const IS_CHESTED = "minecraft:is_chested";
    const char *const BOOSTABLE = "minecraft:boostable";
    const char *const ROTATION_AXIS_ALIGNED = "minecraft:rotation_axis_aligned";
    const char *const IS_COLLIDABLE = "minecraft:is_collidable";
    const char *const BODY_ROTATION_ALWAYS_FOLLOWS_HEAD = "minecraft:body_rotation_always_follows_head";
    const char *const VERTICAL_MOVEMENT_ACTION = "minecraft:vertical_movement_action";

    const int32_t TICKS_PER_SECOND = 20;
    const float MAX_PITCH = 90.0f;

    const float MOUNT_PITCH = 0.5f;
    // a mount turns by a share of the way to its rider's yaw, the smaller the longer the way
    const float TURN_SPAN = 45.0f;
    const float TURN_LEAST = 0.18f;
    const float TURN_RATE = 0.7f;

    const float GROUND_STRAFE = 0.5f;
    const float GROUND_BACKWARDS = 0.25f;
    const float SPRINT_BONUS = 0.1f;
    // of the movement attribute: what the air gives a mount whose rider walks it
    const float RIDDEN_AIR_SPEED = 0.1f;

    const int32_t FULL_CHARGE_TICKS = 10;
    const int32_t RELEASE_PAUSE_TICKS = 10;
    const int32_t FULL_CHARGE = 90;
    const float LEAST_JUMP = 0.4f;
    const float JUMP_SPAN = 0.4f;
    // added ahead by a full jump when the rider goes forward
    const float JUMP_LEAP = 0.4f;
    const int32_t REARING_TICKS = 20;

    const float DEFAULT_BOOST_MULTIPLIER = 1.35f;
    const float DEFAULT_BOOST_SECONDS = 3.0f;

    float numberIn(const json::Value *component, const char *key, float fallback) {
        const json::Value *value = component == nullptr ? nullptr : component->get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    float boundedAxis(float value) {
        return std::isfinite(value) ? std::max(-1.0f, std::min(1.0f, value)) : 0.0f;
    }

    Vector3f boundedMove(float strafe, float forward) {
        strafe = boundedAxis(strafe);
        forward = boundedAxis(forward);
        const float length = std::sqrt(strafe * strafe + forward * forward);
        return length > 1.0f ? Vector3f(strafe / length, 0.0f, forward / length) : Vector3f(strafe, 0.0f, forward);
    }

    void setRideFlag(ServerNetworkHandler &owner, MobActor &mob, ActorFlag flag, bool value) {
        if (mob.getFlags().get(flag) == value)
            return;

        mob.getFlags().set(flag, value);
        owner.syncActorFlags(mob);
    }

    std::string itemIdentifier(const std::string &name) {
        return LegacyItemMapper::getInstance().resolve(name, 0);
    }

    MobActor *controlledMount(ServerNetworkHandler &owner, const ServerPlayer &player) {
        auto *vehicle = RideSystem::resolve(owner, player.getVehicleId());
        if (vehicle == nullptr)
            return nullptr;

        if (!vehicle->hasKind<MobFlagComponent>())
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

    return rider->hasKind<PlayerComponent>() ? static_cast<ServerPlayer *>(rider) : nullptr;
}

void RideControlSystem::receiveInput(ServerNetworkHandler &owner, ServerPlayer &player,
                                     const PlayerAuthInputPacket &packet) {
    MobActor *mob = controlledMount(owner, player);
    if (mob == nullptr)
        return;

    const auto has = [&packet](PlayerAuthInputData flag) { return packet.hasInputFlag((int32_t) flag); };

    VehicleInputIntentComponent intent;
    intent.mRiderId = player.getUniqueId();
    intent.mReceived = true;
    intent.mMove = boundedMove(packet.mMotionX, packet.mMotionY);
    intent.mPitch = std::isfinite(packet.mRotation.x)
                            ? std::max(-MAX_PITCH, std::min(MAX_PITCH, packet.mRotation.x))
                            : 0.0f;
    intent.mYaw = std::isfinite(packet.mRotation.y) ? VectorMath::wrapDegrees(packet.mRotation.y) : 0.0f;
    intent.mJumpHeld = has(PlayerAuthInputData::WantUp) || has(PlayerAuthInputData::JumpDown)
                       || has(PlayerAuthInputData::Jumping) || has(PlayerAuthInputData::StartJumping);
    intent.mSprinting = !has(PlayerAuthInputData::StopSprinting)
                        && (has(PlayerAuthInputData::SprintDown) || has(PlayerAuthInputData::Sprinting)
                            || has(PlayerAuthInputData::StartSprinting));
    mob->_entity().emplace_or_replace<VehicleInputIntentComponent>(intent);
}

bool RideControlSystem::tick(ServerNetworkHandler &owner, MobActor &mob) {
    _tickTimers(owner, mob);
    mob.getRideControl().mIntent = Vector3f();

    const RideControlType type = controlTypeOf(mob);
    if (type == RideControlType::None)
        return false;

    ServerPlayer *rider = type == RideControlType::Item ? _itemController(owner, mob) : controllerOf(owner, mob);
    if (rider == nullptr)
        return false;

    if (type == RideControlType::Item)
        _followRider(owner, mob, *rider);
    else
        _applyIntent(owner, mob, *rider, type);
    // what its own controls last asked for would add up
    mob.clearLocalMoveVelocity();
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

    // a mount led by an item goes once a tick, whatever its rider sends
    const auto type = controlTypeOf(*mob);
    return type != RideControlType::None && type != RideControlType::Item ? mob : nullptr;
}

bool RideControlSystem::tickMovementCatchup(ServerNetworkHandler &owner, MobActor &mob,
                                            const ServerPlayer &expectedRider) {
    if (catchupMount(owner, expectedRider) != &mob || !mob._entity().all_of<VehicleInputIntentComponent>())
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
    _applyIntent(owner, mob, *controllerOf(owner, mob), controlTypeOf(mob));
    mob.clearLocalMoveVelocity();
    mob.getRideControl().mSteered = true;
    if (!stillMounted())
        return false;

    ActorMovementSystem::_travelMob(owner, mob, false);
    if (!stillMounted())
        return false;

    RideSystem::syncPassengerPositions(owner, mob);
    if (stillMounted() && mob.needsMovementSync() && owner.broadcastActorMove(mob) && stillMounted())
        mob.markMovementSynced();
    return true;
}

PhysicsComponent RideControlSystem::physicsOf(const MobActor &mob) {
    PhysicsComponent physics = mob.getPhysics();
    if (!mob.getRideControl().mSteered)
        return physics;

    const RideControlType type = controlTypeOf(mob);
    if (type == RideControlType::Ground)
        physics.mAirSpeed = MoveControl::movementOf(mob) * RIDDEN_AIR_SPEED;
    else if (type == RideControlType::Air || type == RideControlType::Water)
        physics.mFreeCamera = true;
    return physics;
}

ServerPlayer *RideControlSystem::_itemController(ServerNetworkHandler &owner, const MobActor &mob) {
    for (const int64_t passengerId: mob.getPassengers()) {
        Actor *passenger = RideSystem::resolve(owner, passengerId);
        if (passenger == nullptr || !passenger->hasKind<PlayerComponent>())
            continue;

        auto *player = static_cast<ServerPlayer *>(passenger);
        if (_holdsControlItem(mob, *player))
            return player;
    }
    return nullptr;
}

bool RideControlSystem::_holdsControlItem(const MobActor &mob, const ServerPlayer &player) {
    const auto *settings = mob._fields<EntityDefinitions::ItemControllable>(Id::ItemControllable);
    return settings != nullptr
           && (settings->mControlItems.contains(player.getInventory().getItemInHand())
               || settings->mControlItems.contains(player.getInventory().getOffhand()));
}

void RideControlSystem::_tickTimers(ServerNetworkHandler &owner, MobActor &mob) {
    // each one runs under its flag: a mob without them asks the registry nothing
    const ActorFlags &flags = mob.getFlags();
    const entt::handle entity = mob._entity();
    auto *cooldown =
            flags.get(ActorFlag::HasDashCooldown) ? entity.try_get<DashCooldownTimerComponent>() : nullptr;
    if (cooldown != nullptr && --cooldown->mTicks <= 0) {
        entity.remove<DashCooldownTimerComponent>();
        setRideFlag(owner, mob, ActorFlag::HasDashCooldown, false);
        owner.playLevelSound(owner.getLevelFor(mob), "dash_ready", mob.getPosition(), mob.getIdentifier());
    }

    auto *stand = flags.get(ActorFlag::Rearing) ? entity.try_get<HorseStandCounterComponent>() : nullptr;
    if (stand != nullptr && stand->mTicks++ >= REARING_TICKS)
        stopRearing(mob);

    auto *boost = flags.get(ActorFlag::Sprinting) ? entity.try_get<BoostableComponent>() : nullptr;
    if (boost != nullptr && boost->mTicks++ >= boost->mDuration) {
        entity.remove<BoostableComponent>();
        setRideFlag(owner, mob, ActorFlag::Sprinting, false);
    }
}

void RideControlSystem::_applyIntent(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer &rider,
                                     RideControlType type) {
    // a tick without an input asks for nothing, and neither charges nor releases a jump
    const entt::handle entity = mob._entity();
    const auto *received = entity.try_get<VehicleInputIntentComponent>();
    if (received == nullptr)
        return;
    const VehicleInputIntentComponent intent = *received;
    entity.remove<VehicleInputIntentComponent>();
    if (intent.mRiderId != rider.getUniqueId())
        return;

    RideControlState &state = mob.getRideControl();
    state.mRiderPitch = intent.mPitch;
    state.mRiderYaw = intent.mYaw;
    _chargeJump(owner, mob, rider, intent.mJumpHeld);
    _turn(mob, intent);
    if (type == RideControlType::Ground) {
        state.mIntent = _groundIntent(mob, intent);
        mob.setTravelSpeed(_groundSpeed(mob, intent));
    } else {
        state.mIntent = _cameraIntent(mob, intent);
    }
}

void RideControlSystem::_chargeJump(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer &rider, bool held) {
    JumpRidingScaleComponent &charge = rider.getJumpRidingScale();
    if (charge.mTicks < 0 && ++charge.mTicks == 0)
        charge.mScale = 0.0f;

    // the tick it is pressed on counts for nothing
    const bool wasHeld = std::exchange(charge.mHeld, held);
    if (!wasHeld || mob._entity().all_of<DashCooldownTimerComponent>())
        return;

    if (held) {
        const int32_t ticks = ++charge.mTicks;
        // held past the full charge it falls back towards 0.8
        charge.mScale = ticks < FULL_CHARGE_TICKS ? (float) ticks * 0.1f
                                                  : 0.8f + 0.2f / (float) (ticks - FULL_CHARGE_TICKS + 1);
        return;
    }
    charge.mTicks = -RELEASE_PAUSE_TICKS;
    _askJump(owner, mob, (int32_t) std::floor(charge.mScale * 100.0f));
}

void RideControlSystem::_askJump(ServerNetworkHandler &owner, MobActor &mob, int32_t charge) {
    const bool jumps = mob._component(Id::CanPowerJump) != nullptr;
    if (charge < 0 || (!jumps && mob._component(Id::DashAction) == nullptr))
        return;

    const float scale = charge >= FULL_CHARGE ? 1.0f
                                              : LEAST_JUMP + JUMP_SPAN * (float) charge / (float) FULL_CHARGE;
    mob._entity().emplace_or_replace<JumpPendingScaleComponent>(scale);
    if (!jumps)
        return;

    rear(mob);
    // a horse that rears in a vehicle gets out of it
    if (mob.isRiding())
        RideSystem::dismount(owner, mob, false);
}

void RideControlSystem::rear(MobActor &mob) {
    mob._entity().emplace_or_replace<HorseStandCounterComponent>();
    mob.getFlags().set(ActorFlag::Rearing, true);
}

void RideControlSystem::stopRearing(MobActor &mob) {
    mob._entity().remove<HorseStandCounterComponent>();
    mob.getFlags().set(ActorFlag::Rearing, false);
}

void RideControlSystem::land(MobActor &mob) {
    // a dash asked in the air waits for the ground
    if (mob._component(Id::CanPowerJump) == nullptr)
        return;

    mob._entity().remove<JumpPendingScaleComponent>();
    stopRearing(mob);
}

void RideControlSystem::releaseJump(Level &level, MobActor &mob, const MobTravel &travel, Vector3f &motion) {
    const entt::handle entity = mob._entity();
    const auto *pending = entity.try_get<JumpPendingScaleComponent>();
    if (pending == nullptr || mob.isJumping())
        return;

    const float scale = pending->mScale;
    const bool grounded = mob.isOnGround();
    const bool jumps = grounded && mob._component(Id::CanPowerJump) != nullptr;
    const auto *dash = mob._fields<EntityDefinitions::DashAction>(Id::DashAction);
    const bool dashes = dash != nullptr && !entity.all_of<DashCooldownTimerComponent>()
                        && (grounded || (dash->mCanDashUnderwater && (travel.mInWater || travel.mInLava)));
    if (!jumps && !dashes)
        return;

    entity.remove<JumpPendingScaleComponent>();
    const float hold = MovementPhysics::jumpFactor(level, mob.getPosition());
    const MobEffectInstance *jumpBoost = mob.getEffect(MobEffectId::JumpBoost);
    const float boost =
            jumpBoost == nullptr ? 0.0f : MovementPhysics::JUMP_BOOST_PER_LEVEL * (float) jumpBoost->level();
    if (!jumps) {
        _dash(mob, scale, (1.0f + boost) * hold, motion);
        return;
    }

    motion.y = (mob.getJumpStrength() * scale + boost) * hold;
    if (mob.getRideControl().mIntent.z > 0.0f) {
        const float yaw = mob.getRotation().y;
        motion.x -= MovementPhysics::mojangSinDegrees(yaw) * JUMP_LEAP * scale;
        motion.z += MovementPhysics::mojangCosDegrees(yaw) * JUMP_LEAP * scale;
    }
}

void RideControlSystem::_dash(MobActor &mob, float scale, float lift, Vector3f &motion) {
    using Direction = EntityDefinitions::DashAction::Direction;
    const auto *fields = mob._fields<EntityDefinitions::DashAction>(Id::DashAction);
    if (fields == nullptr)
        return;

    const EntityDefinitions::DashAction &dash = *fields;
    const RideControlState &state = mob.getRideControl();
    const float yaw = dash.mDirection == Direction::Entity ? mob.getRotation().y : state.mRiderYaw;
    const float pitch = dash.mDirection == Direction::Passenger ? state.mRiderPitch : 0.0f;
    const float sine = MovementPhysics::mojangSinDegrees(pitch);
    const float cosine = MovementPhysics::mojangCosDegrees(pitch);

    const float forward = scale * dash.mHorizontalMomentum * MoveControl::movementOf(mob);
    const float up = scale * dash.mVerticalMomentum * lift;
    // the rider's pitch turns both the forward and the upward part
    const float ahead = cosine * forward + sine * up;
    motion.x -= MovementPhysics::mojangSinDegrees(yaw) * ahead;
    motion.y += cosine * up - sine * forward;
    motion.z += MovementPhysics::mojangCosDegrees(yaw) * ahead;

    const auto ticks = (int32_t) std::ceil(dash.mCooldownSeconds * (float) TICKS_PER_SECOND);
    if (ticks > 0) {
        mob._entity().emplace_or_replace<DashCooldownTimerComponent>(ticks);
        mob.getFlags().set(ActorFlag::HasDashCooldown, true);
    }
}

void RideControlSystem::_turn(MobActor &mob, const VehicleInputIntentComponent &intent) {
    const float yaw = mob.getRotation().y;
    const float way = VectorMath::wrapDegrees(intent.mYaw - yaw);
    const float share =
            std::max((TURN_SPAN - std::min(std::fabs(way), TURN_SPAN)) / (2.0f * TURN_SPAN), TURN_LEAST);
    const float turned = VectorMath::wrapDegrees(yaw + way * share * TURN_RATE);
    mob.setRotation(Vector3f(intent.mPitch * MOUNT_PITCH, turned, turned));
}

Vector3f RideControlSystem::_groundIntent(const MobActor &mob, const VehicleInputIntentComponent &intent) {
    // a rearing horse stands still, unless it is about to jump
    if (mob.getFlags().get(ActorFlag::Rearing) && mob.isOnGround()
        && !mob._entity().all_of<JumpPendingScaleComponent>())
        return Vector3f();

    const float forward = intent.mMove.z;
    return Vector3f(intent.mMove.x * GROUND_STRAFE, 0.0f, forward > 0.0f ? forward : forward * GROUND_BACKWARDS);
}

float RideControlSystem::_groundSpeed(const MobActor &mob, const VehicleInputIntentComponent &intent) {
    const float speed = MoveControl::movementOf(mob);
    const bool sprints = intent.mSprinting && mob.sprintsUnderRider()
                         && !mob._entity().all_of<DashCooldownTimerComponent>();
    return sprints ? speed + SPRINT_BONUS : speed;
}

Vector3f RideControlSystem::_cameraIntent(const MobActor &mob, const VehicleInputIntentComponent &intent) {
    const auto *camera = mob._fields<EntityDefinitions::FreeCameraControl>(Id::FreeCameraControlled);
    const auto &control = camera == nullptr ? DEFAULT_CAMERA_CONTROL : *camera;
    const float forward = intent.mMove.z < 0.0f ? intent.mMove.z * control.mBackwardsModifier : intent.mMove.z;
    const float sine = MovementPhysics::mojangSinDegrees(intent.mPitch);

    Vector3f result(intent.mMove.x * control.mStrafeModifier, -sine * forward,
                    MovementPhysics::mojangCosDegrees(intent.mPitch) * forward);
    // looking down does not slow it while nothing moves it up or down
    if (sine > 0.0f && result.y < 0.0f && mob.getMotion().y == 0.0f)
        result.z = forward;
    if (intent.mJumpHeld)
        result.y += numberIn(mob.getComponent(VERTICAL_MOVEMENT_ACTION), "vertical_velocity", 0.0f);
    return result;
}

void RideControlSystem::_followRider(ServerNetworkHandler &owner, MobActor &mob, const ServerPlayer &rider) {
    const auto *fields = mob._fields<EntityDefinitions::ControlledByPlayer>(Id::ControlledByPlayer);
    const auto &control = fields == nullptr ? DEFAULT_PLAYER_CONTROL : *fields;

    Vector3f rotation = mob.getRotation();
    const float limit = control.mFractionalRotationLimit;
    const float way = VectorMath::wrapDegrees(rider.getRotation().y - rotation.y) * control.mFractionalRotation;
    rotation.y = VectorMath::wrapDegrees(rotation.y + std::max(-limit, std::min(limit, way)));
    rotation.z = rotation.y;
    mob.setRotation(rotation);

    const float movement = MoveControl::movementOf(mob);
    float drive = movement * control.mMountSpeedMultiplier;
    // a boosted mount sprints too
    if (const auto *boost = mob._entity().try_get<BoostableComponent>())
        drive *= (1.0f + boost->mSpeedMultiplier) * MovementPhysics::SPRINT_SPEED_MULTIPLIER;
    mob.setTravelSpeed(movement);
    mob.getRideControl().mIntent = Vector3f(0.0f, 0.0f, drive);

    if (!mob.isOnGround() || movement <= 0.0f)
        return;
    Level &level = owner.getLevelFor(mob);
    const float reach = MobTravelSystem::groundSpeed(level, mob) / movement * drive * drive;
    if (_isBlockedAhead(level, mob, reach, mob.getPhysics().mStepHeight))
        mob.getJumpControl().jump();
}

bool RideControlSystem::_isBlockedAhead(Level &level, const MobActor &mob, float reach, float stepHeight) {
    const float yaw = mob.getRotation().y;
    const float half = mob.getSize().mWidth * 0.5f;
    float x = -MovementPhysics::mojangSinDegrees(yaw) * reach;
    float z = MovementPhysics::mojangCosDegrees(yaw) * reach;
    // only along the axis it goes the most by
    if (std::fabs(x) > std::fabs(z)) {
        x += std::copysign(half, x);
        z = 0.0f;
    } else {
        x = 0.0f;
        z += std::copysign(half, z);
    }

    const Vector3f position = mob.getPosition();
    const float blockX = std::floor(position.x + x);
    const float blockY = std::floor(position.y);
    const float blockZ = std::floor(position.z + z);
    if (blockX == std::floor(position.x) && blockZ == std::floor(position.z))
        return false;

    const AxisAlignedBB cell(blockX, blockY, blockZ, blockX + 1.0f, blockY + 1.0f, blockZ + 1.0f);
    float top = position.y;
    for (const AxisAlignedBB &shape: level.getCollisionBoxes(cell, &mob)) {
        if (shape.intersectsWith(cell))
            top = std::max(top, shape.mMaxY);
    }
    const float rise = top - position.y;
    return rise > stepHeight && rise <= 1.0f;
}

bool RideControlSystem::tryBoost(ServerNetworkHandler &owner, ServerPlayer &player, bool *started) {
    if (started != nullptr)
        *started = false;
    MobActor *mob = controlledMount(owner, player);
    if (mob == nullptr)
        return false;

    const json::Value *boostable = mob->getComponent(BOOSTABLE);
    const json::Value *items = boostable == nullptr ? nullptr : boostable->get("boost_items");
    if (items == nullptr || !items->isArray())
        return false;

    const entt::handle entity = mob->_entity();
    PlayerInventory &inventory = player.getInventory();
    ItemStack held = inventory.getItemInHand();

    for (const std::unique_ptr<json::Value> &entry: items->mArray) {
        if (!BehaviorItems(entry.get()).contains(held))
            continue;

        if (entity.all_of<BoostableComponent>())
            return true;

        const float seconds = numberIn(boostable, "duration", DEFAULT_BOOST_SECONDS);
        entity.emplace<BoostableComponent>(0, (int32_t) (seconds * (float) TICKS_PER_SECOND),
                                           numberIn(boostable, "speed_multiplier", DEFAULT_BOOST_MULTIPLIER));
        if (started != nullptr)
            *started = true;
        setRideFlag(owner, *mob, ActorFlag::Sprinting, true);
        owner.playLevelSound(owner.getLevelFor(*mob), "boost", mob->getPosition(), mob->getIdentifier());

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

    // a rider's client moves the mount by itself: without the gravity a jump never comes down
    const MobActor::DefinitionPhysics &physics = mob._getDefinitionPhysics();
    setRideFlag(owner, mob, ActorFlag::HasGravity,
                physics.mHasGravity && !mob.getEffects().has(MobEffectId::Levitation));
    setRideFlag(owner, mob, ActorFlag::HasCollision, physics.mHasCollision);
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
    mob.getRideControl() = RideControlState();
    mob._entity().remove<VehicleInputIntentComponent, JumpPendingScaleComponent>();
}

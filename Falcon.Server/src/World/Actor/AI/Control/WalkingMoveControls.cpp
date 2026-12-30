#include "World/Actor/AI/Control/WalkingMoveControls.h"

#include "World/Actor/AI/Control/JumpControl.h"
#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>
#include <optional>
#include <random>

namespace {
    const float ARRIVAL_DISTANCE_SQUARED = 0.1f;
    // a point this much higher does not count as reached from below
    const float ARRIVAL_MAX_RISE = 0.25f;
    const float MIN_JUMP_RISE = 0.009f;
    const float MIN_SWIM_DISTANCE = 0.00000025f;
    // what the travel takes from a sinking mob
    const float SINK_SPEED = 0.02f;
    const float WATER_RISE_FACTOR = 0.1f;
    const float FAST_HOP_SPEED = 0.8f;
    const float HOP_SPEED_FACTOR = 1.5f;
    const float TICKS_PER_SECOND = 20.0f;
    const char *const DYNAMIC_JUMP_COMPONENT = "minecraft:jump.dynamic";

    std::mt19937 &hopRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    float lengthSquared(const Vector3f &delta) {
        return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    }

    // the height of the collision box where the mob is headed
    float obstacleHeight(ServerNetworkHandler &owner, const MobActor &mob, const Vector3f &wanted) {
        const int32_t x = (int32_t) std::floor(wanted.x);
        const int32_t y = (int32_t) std::floor(wanted.y);
        const int32_t z = (int32_t) std::floor(wanted.z);
        const BlockState *state = owner.getLevelFor(mob).peekBlockPtr(x, y, z);
        if (state == nullptr)
            return 0.0f;

        const AxisAlignedBB shape = BlockShape::getShapeAt(*state, x, y, z, &mob);
        return shape.mMaxY - shape.mMinY;
    }
}

void BasicMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                            JumpControl &jumpControl) {
    if (mob.hasGravity())
        mob.setLocalMoveVelocity(std::nullopt, std::nullopt, 0.0f);

    if (!control.hasWanted()) {
        control.setPace(0.0f);
        return;
    }

    const Vector3f delta = offsetFromFeet(owner, mob, control.getWantedPosition());
    if (mob.getFlags().get(ActorFlag::Charging) || !mob.hasGravity()) {
        dash(owner, mob, control, delta);
        return;
    }

    if (lengthSquared(delta) < ARRIVAL_DISTANCE_SQUARED && delta.y < ARRIVAL_MAX_RISE) {
        control.stop();
        return;
    }

    const float speed = MoveControl::movementOf(mob) * control.getSpeed();
    turn(mob, walkingYaw(mob, control, delta, speed));
    mob.setTravelSpeed(updatePace(mob, control, control.getWantedPosition(), speed));

    if (delta.y <= MIN_JUMP_RISE || !isNextTo(mob, delta))
        return;
    if (isInWater(owner, mob) || delta.y > mob.getPhysics().mStepHeight)
        jumpControl.jump();
}

void AmphibiousMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                                 JumpControl &jumpControl) {
    if (!isInWater(owner, mob)) {
        BasicMoveControl::tick(owner, mob, control, jumpControl);
        return;
    }

    if (!control.hasWanted() || mob.getNavigation().getPath() == nullptr) {
        mob.setTravelSpeed(0.0f);
        return;
    }

    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f position = mob.getPosition();
    Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    const float half = mob.getSize().mHeight * 0.5f;
    delta.y += delta.y > 0.0f ? half : -half;
    face(mob, delta, control.getMaxTurn());

    const float speed = updatePace(mob, control, wanted, mob.getPhysics().mUnderwaterSpeed * control.getSpeed());
    mob.setTravelSpeed(speed);
    addMotion(mob, 0.0f, speed * delta.y / std::sqrt(lengthSquared(delta)) * WATER_RISE_FACTOR, 0.0f);
}

void GenericMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                              JumpControl &jumpControl) {
    if (mob.hasGravity())
        mob.setLocalMoveVelocity(std::nullopt, 0.0f, 0.0f);

    if (!control.hasWanted()) {
        control.setPace(0.0f);
        return;
    }

    if (mob.getFlags().get(ActorFlag::Swimming)) {
        _swim(owner, mob, control);
        return;
    }

    mob.setLocalMoveVelocity(std::nullopt, 0.0f, std::nullopt);
    Vector3f wanted = control.getWantedPosition();
    Vector3f delta = offsetFromFeet(owner, mob, wanted);
    const float height = obstacleHeight(owner, mob, wanted);
    if (height > 0.0f && height < 1.0f)
        delta.y += height <= delta.y ? -height : height;

    if (mob.getFlags().get(ActorFlag::Charging) || !mob.hasGravity()) {
        dash(owner, mob, control, delta);
        return;
    }

    if (lengthSquared(delta) < ARRIVAL_DISTANCE_SQUARED) {
        control.stop();
        return;
    }

    const float speed = MoveControl::movementOf(mob) * control.getSpeed();
    turn(mob, walkingYaw(mob, control, delta, speed));
    wanted.y += height;
    mob.setTravelSpeed(updatePace(mob, control, wanted, speed));

    if (delta.y > MIN_JUMP_RISE && isNextTo(mob, delta))
        jumpControl.jump();
}

void GenericMoveControl::_swim(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control) {
    const Vector3f position = mob.getPosition();
    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    const float length = std::sqrt(lengthSquared(delta));
    if (length < MIN_SWIM_DISTANCE)
        return;

    face(mob, delta, control.getMaxTurn());
    const float speed = MoveControl::movementOf(mob) * control.getSpeed();
    mob.setTravelSpeed(updatePace(mob, control, wanted, speed));
    const float horizontal = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    mob.setLocalMoveVelocity(std::nullopt, speed * delta.y / length, speed * horizontal / length);
    if (MobTravelSystem::sinks(owner.getLevelFor(mob), mob))
        addMotion(mob, 0.0f, SINK_SPEED, 0.0f);

    lookAlong(mob, delta, length);
}

SkipMoveControl::HopData SkipMoveControl::_hopData(const MobActor &mob, Hop hop) {
    if (hop == Hop::None)
        return {0.0f, 0.0f, 30, 1};
    // over an obstacle: no component sets this one
    if (hop == Hop::Jump)
        return {1.0f, 0.4f, 14, 5};

    HopData data = hop == Hop::Fast ? HopData{1.75f, 0.15f, 1, 15} : HopData{0.8f, 0.25f, 15, 18};
    const json::Value *component = mob.getComponent(DYNAMIC_JUMP_COMPONENT);
    const json::Value *fields =
            component == nullptr ? nullptr : component->get(hop == Hop::Fast ? "fast_skip_data" : "regular_skip_data");
    if (fields == nullptr)
        return data;

    if (const json::Value *scale = fields->get("distance_scale"))
        data.mSpeed = (float) scale->number(data.mSpeed);
    if (const json::Value *height = fields->get("height"))
        data.mPower = (float) height->number(data.mPower);
    if (const json::Value *delay = fields->get("jump_delay"))
        data.mDelay = (int32_t) delay->number(data.mDelay);
    if (const json::Value *animation = fields->get("animation_duration"))
        data.mAnimation = (int8_t) animation->number(data.mAnimation);
    return data;
}

void SkipMoveControl::_hop(MobActor &mob, MoveControl &control, JumpControl &jumpControl, Hop hop) {
    const HopData data = _hopData(mob, hop);
    mHopping = true;
    // the path keeps the speed of the hop until the landing
    mob.getNavigation().setSpeed(data.mSpeed * HOP_SPEED_FACTOR);
    control.setSpeed(data.mSpeed * HOP_SPEED_FACTOR);
    jumpControl.hop(data.mPower);
    mob.startHopAnimation(data.mAnimation);
}

void SkipMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                           JumpControl &jumpControl) {
    // a landing takes the speed away: without a new one, the rest of the path is hopped as it began
    Hop hop = control.getSpeed() > FAST_HOP_SPEED ? Hop::Fast : control.getSpeed() > 0.0f ? Hop::Regular : mPathHop;
    if (mDelay > 0)
        mDelay--;

    const bool onGround = mob.isOnGround();
    if (onGround && !mWasOnGround) {
        mHopping = false;
        mDelay = _hopData(mob, hop).mDelay;
        hop = Hop::None;
    }
    mWasOnGround = onGround;

    const Vector3f position = mob.getPosition();
    const Path *path = mob.getNavigation().getPath();
    if (onGround && mDelay == 0 && path != nullptr) {
        const Vector3f &next = path->current();
        turn(mob, yawOf(Vector3f(next.x - position.x, 0.0f, next.z - position.z)));
        if (hop != Hop::None)
            mPathHop = hop;
        _hop(mob, control, jumpControl, hop);
    }

    if (onGround && !mHopping) {
        mob.getNavigation().setSpeed(0.0f);
        control.setSpeed(0.0f);
    }

    if (mob.hasGravity())
        mob.setLocalMoveVelocity(std::nullopt, std::nullopt, 0.0f);
    if (!control.hasWanted())
        return;

    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    if (mob.getFlags().get(ActorFlag::Charging) || !mob.hasGravity()) {
        dash(owner, mob, control, delta);
        return;
    }

    if (lengthSquared(delta) < ARRIVAL_DISTANCE_SQUARED) {
        control.stop();
        return;
    }

    // a rabbit does not turn faster while it speeds up
    turn(mob, walkingYaw(mob, control, delta, 0.0f));
    mob.setTravelSpeed(MoveControl::movementOf(mob) * control.getSpeed());
    if (delta.y > MIN_JUMP_RISE && isNextTo(mob, delta))
        _hop(mob, control, jumpControl, Hop::Jump);
}

JumpMoveControl::JumpMoveControl(const EntityDefinitions::MovementControl &definition)
        : mMinimumDelay(definition.mMinimumJumpDelay), mMaximumDelay(definition.mMaximumJumpDelay),
          mDelay(_rollDelay()) {}

int32_t JumpMoveControl::_rollDelay() const {
    const float share = std::uniform_real_distribution<float>(0.0f, 1.0f)(hopRandom());
    return (int32_t) ((mMinimumDelay + (mMaximumDelay - mMinimumDelay) * share) * TICKS_PER_SECOND);
}

void JumpMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                           JumpControl &jumpControl) {
    (void) owner;
    const LookControl &lookControl = mob.getLookControl();
    Vector3f rotation = mob.getRotation();
    if (lookControl.hasWantedRotation())
        rotation.y = LookControl::turnTowards(rotation.y, lookControl.getWantedYaw(), control.getMaxTurn());
    else if (lookControl.hasLookAt())
        rotation.y = LookControl::turnTowards(
                rotation.y, LookControl::yawTowards(mob.getPosition(), lookControl.getLookAt()), control.getMaxTurn());
    rotation.z = rotation.y;
    mob.setRotation(rotation);

    if (!control.hasWanted()) {
        mob.setLocalMoveVelocity(std::nullopt, std::nullopt, 0.0f);
        return;
    }

    control.stop();
    mob.setTravelSpeed(MoveControl::movementOf(mob) * control.getSpeed());
    if (!mob.isOnGround())
        return;

    if (mDelay-- <= 1) {
        mDelay = _rollDelay();
        jumpControl.jump();
    } else {
        mob.setTravelSpeed(0.0f);
    }
}

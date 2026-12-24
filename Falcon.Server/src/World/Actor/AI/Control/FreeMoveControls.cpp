#include "World/Actor/AI/Control/FreeMoveControls.h"

#include "World/Actor/AI/Control/JumpControl.h"
#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace {
    const float RADIANS_TO_DEGREES = 57.29577951308232f;
    const float DEGREES_TO_RADIANS = 0.017453292f;
    const float HALF_TURN = 180.0f;

    const float FLY_ACCELERATION = 0.05f;
    const float FLY_ARRIVAL_BRAKE = 0.25f;

    const float HOVER_BRAKE = 0.95f;
    const float HOVER_ARRIVAL_BRAKE = 0.35f;
    const float HOVER_ARRIVAL_DISTANCE_SQUARED = 0.01f;
    const float HOVER_MIN_OFFSET_SQUARED = 0.0001f;

    const float GLIDE_MAX_TURN = 4.0f;
    // a smaller turn counts as straight ahead
    const float GLIDE_STRAIGHT_TURN = 3.0f;
    const float GLIDE_CLIMB_SHORTENING = 0.7f;
    const float GLIDE_TURNING_STEP = 0.025f;
    const float GLIDE_STRAIGHT_STEP = 0.005f;
    const float GLIDE_TOP_SPEED = 1.8f;
    const float GLIDE_STEERING = 0.2f;
    const float GLIDE_YAW_RATE = 60.0f;
    const float GLIDE_PITCH_RATE = 20.0f;
    const int32_t GLIDE_MAX_COLLISIONS = 4;

    const float SWAY_MIN_DISTANCE = 0.0005f;
    const float SWAY_MIN_TURN_DISTANCE_SQUARED = 0.05f;
    const float SWAY_BOB_FREQUENCY = 0.75f;
    const float SWAY_BOB_AMPLITUDE = 0.05f;
    const float SWAY_RISE_FACTOR = 0.1f;
    const float SWAY_MAX_STEEPNESS = 1.25f;
    const float SWAY_STEEPNESS_PER_BLOCK = 5.0f;

    // what the travel takes from a sinking mob
    const float SINK_SPEED = 0.02f;
    const float MIN_SWIM_DISTANCE = 0.00000025f;
    const float MIN_SPEED = 1.1920929e-7f;

    const float DOLPHIN_MAX_TURN = 10.0f;
    const float DOLPHIN_MAX_PITCH = 85.0f;
    const float DOLPHIN_PITCH_RATE = 5.0f;
    const float BREACH_PITCH_RATE = 360.0f;
    const float BREACH_PUSH = 0.4f;
    const int32_t BREACH_LENGTH = 5;
    const float WATER_PROBE_HEIGHT = 0.5f;

    float lengthSquared(const Vector3f &delta) {
        return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    }

    float approach(float value, float target, float step) {
        return target > value ? std::min(target, value + step) : std::max(target, value - step);
    }

    bool isWater(Level &level, int32_t x, int32_t y, int32_t z) {
        for (int layer = 0; layer < 2; ++layer) {
            const BlockState *state = level.peekBlockPtr(x, y, z, layer);
            if (state != nullptr && LiquidView(*state).isWater())
                return true;
        }
        return false;
    }

    bool isBodyInWater(ServerNetworkHandler &owner, const MobActor &mob) {
        const Vector3f position = mob.getPosition();
        return LiquidBlocksFetch::at(owner.getLevelFor(mob),
                                     Vector3f(position.x, position.y + WATER_PROBE_HEIGHT, position.z)).water;
    }
}

void FlyMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                          JumpControl &jumpControl) {
    (void) owner;
    (void) jumpControl;
    if (!control.hasWanted())
        return;

    control.stop();
    const Vector3f position = mob.getPosition();
    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    const float length = std::sqrt(lengthSquared(delta));
    if (ActorPushSystem::boundingBoxOf(mob).getAverageEdgeLength() > length) {
        const Vector3f motion = mob.getMotion();
        mob.setMotion(Vector3f(motion.x * FLY_ARRIVAL_BRAKE, motion.y * FLY_ARRIVAL_BRAKE,
                               motion.z * FLY_ARRIVAL_BRAKE));
    }

    if (length > 0.0f) {
        const float scale = FLY_ACCELERATION * control.getSpeed() * MoveControl::movementOf(mob) / length;
        addMotion(mob, delta.x * scale, delta.y * scale, delta.z * scale);
    }
    face(mob, mob.getMotion(), HALF_TURN);
}

void HoverMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                            JumpControl &jumpControl) {
    (void) jumpControl;
    if (mob.getFlags().get(ActorFlag::HasGravity)) {
        mob.getFlags().set(ActorFlag::HasGravity, false);
        owner.syncActorFlags(mob);
    }
    mob.setOnGround(false);
    mob.resetFallDistance();
    mob.clearLocalMoveVelocity();

    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob);
    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f delta(wanted.x - (box.mMinX + box.mMaxX) * 0.5f, wanted.y - (box.mMinY + box.mMaxY) * 0.5f,
                         wanted.z - (box.mMinZ + box.mMaxZ) * 0.5f);
    const float horizontalSquared = delta.x * delta.x + delta.z * delta.z;
    const float edge = box.getAverageEdgeLength();
    const float brake = edge * edge > horizontalSquared ? HOVER_ARRIVAL_BRAKE : HOVER_BRAKE;
    const Vector3f motion = mob.getMotion();
    mob.setMotion(Vector3f(motion.x * brake, motion.y * brake, motion.z * brake));

    if (!control.hasWanted()) {
        control.setPace(0.0f);
        return;
    }

    if (lengthSquared(delta) < HOVER_ARRIVAL_DISTANCE_SQUARED) {
        control.stop();
        return;
    }

    const LiquidContact liquid = MobTravelSystem::liquidAround(owner.getLevelFor(mob), mob);
    const PhysicsComponent physics = mob.getPhysics();
    const float mediumSpeed = liquid.water ? physics.mUnderwaterSpeed
                                           : liquid.lava ? physics.mLavaSpeed : physics.mAirSpeed;
    if (mediumSpeed <= 0.0f)
        return;

    const float speed = mediumSpeed * control.getSpeed();
    mob.setTravelSpeed(updatePace(mob, control, wanted, speed));
    turn(mob, walkingYaw(mob, control, delta, speed));
    const float up = delta.y * delta.y > HOVER_MIN_OFFSET_SQUARED
                             ? std::copysign(std::min(std::fabs(delta.y), speed), delta.y) : 0.0f;
    const float forward = horizontalSquared > HOVER_MIN_OFFSET_SQUARED ? mob.getTravelSpeed() : 0.0f;
    mob.setLocalMoveVelocity(std::nullopt, up, forward);
}

GlideMoveControl::GlideMoveControl(const EntityDefinitions::MovementControl &definition)
        : mStartSpeed(definition.mStartSpeed), mTurningSpeed(definition.mTurningSpeed),
          mSpeed(definition.mStartSpeed) {}

void GlideMoveControl::_hitWall(MobActor &mob, const MoveControl &control) {
    turn(mob, mob.getRotation().y + HALF_TURN);
    mSpeed = mStartSpeed;
    if (mCollisions == 0)
        mBlockedPosition = control.getWantedPosition();
    mCollisions++;
}

void GlideMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                            JumpControl &jumpControl) {
    (void) owner;
    (void) jumpControl;
    if (!control.hasWanted())
        return;

    if (mob.hasHorizontalCollision())
        _hitWall(mob, control);
    if (mCollisions >= GLIDE_MAX_COLLISIONS) {
        if (mBlockedPosition == control.getWantedPosition())
            control.stop();
        mCollisions = 0;
    }

    const Vector3f position = mob.getPosition();
    const Vector3f &wanted = control.getWantedPosition();
    float dx = wanted.x - position.x;
    const float dy = wanted.y - position.y;
    float dz = wanted.z - position.z;
    // aims short of a point far above or below
    const float distance = std::sqrt(dx * dx + dz * dz);
    if (distance != 0.0f) {
        const float share = 1.0f - std::fabs(dy * GLIDE_CLIMB_SHORTENING) / distance;
        dx *= share;
        dz *= share;
    }

    const float previousYaw = mob.getRotation().y;
    face(mob, Vector3f(dx, dy, dz), GLIDE_MAX_TURN);
    const float yaw = mob.getRotation().y;
    if (std::fabs(VectorMath::wrapDegrees(previousYaw - yaw)) < GLIDE_STRAIGHT_TURN)
        mSpeed = approach(mSpeed, MoveControl::movementOf(mob) * control.getSpeed(),
                          std::fabs(GLIDE_STRAIGHT_STEP * GLIDE_TOP_SPEED / mSpeed));
    else
        mSpeed = approach(mSpeed, mTurningSpeed * control.getSpeed(), GLIDE_TURNING_STEP);

    const float horizontal = std::sqrt(dx * dx + dz * dz);
    const float climb = std::atan2(dy, horizontal);
    LookControl &lookControl = mob.getLookControl();
    // the game gives a glider the pitch upside down
    if (!lookControl.hasLookAt())
        lookControl.setWantedRotation(climb * RADIANS_TO_DEGREES, yaw, GLIDE_YAW_RATE, GLIDE_PITCH_RATE);

    Vector3f course;
    const float length = std::sqrt(horizontal * horizontal + dy * dy);
    if (length > MIN_SPEED) {
        const float heading = (yaw + 90.0f) * DEGREES_TO_RADIANS;
        course = Vector3f(std::cos(heading) * mSpeed * std::fabs(dx / length),
                          std::sin(climb) * mSpeed * std::fabs(dy / length),
                          std::sin(heading) * mSpeed * std::fabs(dz / length));
    }
    const Vector3f motion = mob.getMotion();
    addMotion(mob, (course.x - motion.x) * GLIDE_STEERING, (course.y - motion.y) * GLIDE_STEERING,
              (course.z - motion.z) * GLIDE_STEERING);
    mob.resetFallDistance();
}

SwayMoveControl::SwayMoveControl(const EntityDefinitions::MovementControl &definition)
        : mAmplitude(definition.mSwayAmplitude), mFrequency(definition.mSwayFrequency) {}

void SwayMoveControl::_sway(MobActor &mob, float dy) const {
    const float phase = (float) (mob.getLifetimeTicks() + (int32_t) std::llabs(mob.getUniqueId() % 100));
    const float swing = std::sin(phase * mFrequency) * mAmplitude;
    const float yaw = mob.getRotation().y * DEGREES_TO_RADIANS;
    const float sine = std::sin(yaw);
    const float cosine = std::cos(yaw);
    const float bob = std::sin(phase * SWAY_BOB_FREQUENCY) * SWAY_BOB_AMPLITUDE;
    addMotion(mob, swing * cosine, (cosine + sine) * bob * 0.5f + mob.getTravelSpeed() * dy * SWAY_RISE_FACTOR,
              swing * sine);
}

void SwayMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                           JumpControl &jumpControl) {
    (void) jumpControl;
    const Vector3f &wanted = control.getWantedPosition();
    if (!control.hasWanted() || wanted == Vector3f()) {
        mob.setTravelSpeed(0.0f);
        mob.clearLocalMoveVelocity();
        control.setMoving(false);
        return;
    }

    control.stop();
    const Vector3f position = mob.getPosition();
    const Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    const float length = std::sqrt(lengthSquared(delta));
    if (length < SWAY_MIN_DISTANCE)
        return;

    if (delta.x * delta.x + delta.z * delta.z >= SWAY_MIN_TURN_DISTANCE_SQUARED)
        face(mob, delta, control.getMaxTurn());
    if (mAmplitude > 0.0f && isInWater(owner, mob))
        _sway(mob, delta.y);

    const float speed = MoveControl::movementOf(mob) * control.getSpeed();
    mob.setTravelSpeed(speed);
    control.setMoving(true);

    // rises or dives with its nose, faster the further the point is above or below
    const float pitch = mob.getRotation().x * DEGREES_TO_RADIANS;
    const float sine = std::sin(pitch);
    const float steepness = std::max(std::fabs(sine), std::min(std::fabs(delta.y * SWAY_STEEPNESS_PER_BLOCK),
                                                               SWAY_MAX_STEEPNESS));
    const float up = sine < 0.0f ? steepness : sine > 0.0f ? -steepness : 0.0f;
    mob.setLocalMoveVelocity(std::nullopt, up * speed, std::cos(pitch) * speed);
    if (MobTravelSystem::sinks(owner.getLevelFor(mob), mob))
        addMotion(mob, 0.0f, SINK_SPEED, 0.0f);
    lookAlong(mob, delta, length);
}

void DolphinMoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control,
                              JumpControl &jumpControl) {
    if (mBreaching) {
        _tickBreach(owner, mob, control);
        return;
    }

    if (control.takeBreachRequest()) {
        _leap(owner, mob, jumpControl);
        return;
    }

    if (!control.hasWanted()) {
        mob.setTravelSpeed(0.0f);
        mob.clearLocalMoveVelocity();
        control.setMoving(false);
        return;
    }

    control.stop();
    const Vector3f position = mob.getPosition();
    const Vector3f &wanted = control.getWantedPosition();
    const Vector3f delta(wanted.x - position.x, wanted.y - position.y, wanted.z - position.z);
    if (std::sqrt(lengthSquared(delta)) < MIN_SWIM_DISTANCE)
        return;

    turn(mob, LookControl::turnTowards(mob.getRotation().y, yawOf(delta), DOLPHIN_MAX_TURN));
    const Vector3f rotation = mob.getRotation();
    mob.setLookRotation(rotation.x, rotation.y);
    control.setMoving(true);
    if (!isBodyInWater(owner, mob)) {
        mob.setTravelSpeed(MoveControl::movementOf(mob) * control.getSpeed());
        return;
    }

    // the definition's speed: its class swims at the speed asked here
    const float speed = mob.MobActor::getPhysics().mUnderwaterSpeed * control.getSpeed();
    mob.setTravelSpeed(speed);
    const float horizontal = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    float dive = std::clamp(-std::atan2(delta.y, horizontal) * RADIANS_TO_DEGREES, -DOLPHIN_MAX_PITCH,
                            DOLPHIN_MAX_PITCH);
    const BlockState *below = owner.getLevelFor(mob).peekBlockPtr((int32_t) std::floor(position.x),
                                                                  (int32_t) std::floor(position.y) - 1,
                                                                  (int32_t) std::floor(position.z));
    // over the bottom it rises at once, its body still flat
    if (below == nullptr || !BlockShape::isFullCube(*below)) {
        LookControl &lookControl = mob.getLookControl();
        if (!lookControl.hasLookAt())
            lookControl.setWantedRotation(dive, rotation.y, DOLPHIN_MAX_TURN, DOLPHIN_PITCH_RATE);
        dive = rotation.x;
    }
    mob.setLocalMoveVelocity(std::nullopt, -std::sin(dive * DEGREES_TO_RADIANS) * speed,
                             std::cos(rotation.x * DEGREES_TO_RADIANS) * speed);
}

void DolphinMoveControl::_tickBreach(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control) {
    mob.getNavigation().stop(mob);
    control.stop();
    control.takeBreachRequest();

    const Vector3f motion = mob.getMotion();
    turn(mob, LookControl::turnTowards(mob.getRotation().y, yawOf(motion), DOLPHIN_MAX_TURN));
    if ((motion.y < MIN_SPEED && isBodyInWater(owner, mob)) || mob.isOnGround()) {
        mBreaching = false;
        return;
    }

    LookControl &lookControl = mob.getLookControl();
    if (!lookControl.hasLookAt())
        lookControl.setWantedRotation(
                -std::atan2(motion.y, std::sqrt(motion.x * motion.x + motion.z * motion.z)) * RADIANS_TO_DEGREES,
                mob.getRotation().y, DOLPHIN_MAX_TURN, BREACH_PITCH_RATE);
}

void DolphinMoveControl::_leap(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl) {
    mBreaching = true;
    Vector3f motion = mob.getMotion();
    motion.y = 0.0f;

    const float yaw = mob.getRotation().y * DEGREES_TO_RADIANS;
    const float sine = std::sin(yaw);
    const float cosine = std::cos(yaw);
    const bool alongX = std::fabs(cosine) <= std::fabs(sine);
    const int32_t dx = !alongX ? 0 : sine < 0.0f ? 1 : -1;
    const int32_t dz = alongX ? 0 : cosine > 0.0f ? 1 : -1;
    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    // ahead, on either side, then back
    const int32_t directions[][2] = {{dx, dz}, {dz, dx}, {-dz, -dx}, {-dx, -dz}};
    for (const auto &direction: directions) {
        if (!_canLeap(level, position, direction[0], direction[1]))
            continue;
        motion.x += (float) direction[0] * BREACH_PUSH;
        motion.z += (float) direction[1] * BREACH_PUSH;
        break;
    }

    mob.setMotion(motion);
    if (motion.x != 0.0f || motion.z != 0.0f)
        turn(mob, yawOf(motion));
    jumpControl.jump();
}

bool DolphinMoveControl::_canLeap(Level &level, const Vector3f &position, int32_t dx, int32_t dz) {
    int32_t x = (int32_t) std::floor(position.x);
    int32_t y = (int32_t) std::floor(position.y);
    int32_t z = (int32_t) std::floor(position.z);
    while (y <= LevelChunk::MAX_Y && isWater(level, x, y, z))
        ++y;
    --y;

    for (int32_t step = 0; step < BREACH_LENGTH; ++step) {
        x += dx;
        z += dz;
        const BlockState *above = level.peekBlockPtr(x, y + 1, z);
        if (!isWater(level, x, y, z) || above == nullptr || above->mName != BlockNames::AIR)
            return false;
    }
    return true;
}

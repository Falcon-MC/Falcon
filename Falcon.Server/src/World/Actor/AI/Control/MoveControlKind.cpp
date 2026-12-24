#include "World/Actor/AI/Control/MoveControlKind.h"

#include "World/Actor/AI/Control/FreeMoveControls.h"
#include "World/Actor/AI/Control/LookControl.h"
#include "World/Actor/AI/Control/MoveControl.h"
#include "World/Actor/AI/Control/WalkingMoveControls.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Level.h"
#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>

namespace {
    const float DASH_ACCELERATION = 0.05f;
    const float PACE_STEP = 0.1f;
    // walking down, a mob keeps to this speed
    const float MAX_DESCENT_PACE = 0.25f;
    const float MIN_TURN_DISTANCE = 0.05f;
    const float MAX_TURN_DISTANCE = 0.25f;
    const float LOOK_EASING = 0.125f;
    const float LOOK_YAW_RATE = 10.0f;
    const float LOOK_PITCH_RATE = 40.0f;

    bool sameBlock(const Vector3f &left, const Vector3f &right) {
        return std::floor(left.x) == std::floor(right.x) && std::floor(left.y) == std::floor(right.y)
               && std::floor(left.z) == std::floor(right.z);
    }
}

std::shared_ptr<MoveControlKind> MoveControlKind::create(const EntityDefinitions::MovementControl &definition) {
    using Kind = EntityDefinitions::MovementControl::Kind;
    switch (definition.mKind) {
        case Kind::Generic:
            return std::make_shared<GenericMoveControl>();
        case Kind::Sway:
            return std::make_shared<SwayMoveControl>(definition);
        case Kind::Skip:
            return std::make_shared<SkipMoveControl>();
        case Kind::Jump:
            return std::make_shared<JumpMoveControl>(definition);
        case Kind::Glide:
            return std::make_shared<GlideMoveControl>(definition);
        case Kind::Fly:
            return std::make_shared<FlyMoveControl>();
        case Kind::Hover:
            return std::make_shared<HoverMoveControl>();
        case Kind::Amphibious:
            return std::make_shared<AmphibiousMoveControl>();
        case Kind::Dolphin:
            return std::make_shared<DolphinMoveControl>();
        case Kind::Basic:
            break;
    }
    return std::make_shared<BasicMoveControl>();
}

float MoveControlKind::walkingYaw(const MobActor &mob, const MoveControl &control, const Vector3f &delta,
                                  float speed) {
    const float yaw = mob.getRotation().y;
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(mob);
    const float width = ((box.mMaxX - box.mMinX) + (box.mMaxZ - box.mMinZ)) * 0.5f;
    const float reach = std::clamp(width * 0.25f, MIN_TURN_DISTANCE, MAX_TURN_DISTANCE);
    if (delta.x * delta.x + delta.z * delta.z <= reach * reach)
        return yaw;

    const float pace = control.getPace();
    float maxTurn = control.getMaxTurn();
    if (speed > pace && pace > 0.0f)
        maxTurn = std::clamp(maxTurn * speed / pace, maxTurn, maxTurn * 2.0f);
    return LookControl::turnTowards(yaw, yawOf(delta), maxTurn);
}

float MoveControlKind::updatePace(const MobActor &mob, MoveControl &control, const Vector3f &wanted, float speed) {
    const float pace = control.getPace();
    const Path *path = mob.getNavigation().getPath();
    if (path == nullptr)
        return pace;

    Vector3f from = mob.getPosition();
    if (!mob.isOnGround() || mob.getFlags().get(ActorFlag::Swimming))
        from.y += mob.getSize().mHeight * 0.5f;
    const float distanceSquared = VectorMath::distanceSquared(from, wanted);

    float next = speed;
    if (distanceSquared < 1.0f && sameBlock(path->last(), control.getWantedPosition()))
        next = speed * std::max(0.5f, distanceSquared);
    else if (speed > pace)
        next = std::min(speed, pace + speed * PACE_STEP);

    if (next > MAX_DESCENT_PACE && mob.getPosition().y > control.getWantedPosition().y) {
        const float movement = MoveControl::movementOf(mob);
        next = MAX_DESCENT_PACE;
        if (pace > movement)
            next = std::min(next, std::max(movement, pace - speed * PACE_STEP));
    }

    control.setPace(next);
    return next;
}

void MoveControlKind::dash(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, const Vector3f &delta) {
    const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    if (ActorPushSystem::boundingBoxOf(mob).getAverageEdgeLength() > length) {
        control.stop();
        const Vector3f motion = mob.getMotion();
        mob.setMotion(Vector3f(motion.x * 0.5f, motion.y * 0.5f, motion.z * 0.5f));
        return;
    }

    const float scale = DASH_ACCELERATION * control.getSpeed() / length;
    addMotion(mob, delta.x * scale, delta.y * scale, delta.z * scale);

    Vector3f ahead = mob.getMotion();
    if (const Actor *target = mob.getTarget(owner)) {
        const Vector3f position = mob.getPosition();
        const Vector3f aim = target->getPosition();
        ahead = Vector3f(aim.x - position.x, 0.0f, aim.z - position.z);
    }
    face(mob, ahead, control.getMaxTurn());
}

float MoveControlKind::yawOf(const Vector3f &direction) {
    return LookControl::yawTowards(Vector3f(), direction);
}

void MoveControlKind::turn(MobActor &mob, float yaw) {
    const float body = mob.getBodyRotation();
    Vector3f rotation = mob.getRotation();
    rotation.y = yaw;
    mob.setRotation(rotation);
    mob.setBodyRotation(body);
}

void MoveControlKind::face(MobActor &mob, const Vector3f &direction, float maxTurn) {
    Vector3f rotation = mob.getRotation();
    rotation.y = LookControl::turnTowards(rotation.y, yawOf(direction), maxTurn);
    mob.setRotation(rotation);
}

void MoveControlKind::addMotion(MobActor &mob, float x, float y, float z) {
    const Vector3f motion = mob.getMotion();
    mob.setMotion(Vector3f(motion.x + x, motion.y + y, motion.z + z));
}

Vector3f MoveControlKind::offsetFromFeet(ServerNetworkHandler &owner, const MobActor &mob, const Vector3f &wanted) {
    const Actor *vehicle = mob.isRiding() ? RideSystem::resolve(owner, mob.getVehicleId()) : nullptr;
    const Actor &walker = vehicle != nullptr ? *vehicle : mob;
    const Vector3f position = walker.getPosition();
    return Vector3f(wanted.x - position.x, wanted.y - ActorPushSystem::boundingBoxOf(walker).mMinY,
                    wanted.z - position.z);
}

bool MoveControlKind::isInWater(ServerNetworkHandler &owner, const MobActor &mob) {
    return MobTravelSystem::liquidAround(owner.getLevelFor(mob), mob).water;
}

bool MoveControlKind::sinks(ServerNetworkHandler &owner, const MobActor &mob) {
    if (mob.getNavigation().getOptions().mCanSink)
        return true;

    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    const float half = mob.getSize().mHeight * 0.5f;
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t z = (int32_t) std::floor(position.z);
    return BlockQuery::isAirAt(level, Vector3i(x, (int32_t) std::floor(position.y + half), z))
           || BlockQuery::isAirAt(level, Vector3i(x, (int32_t) std::floor(position.y - half), z));
}

bool MoveControlKind::isNextTo(const MobActor &mob, const Vector3f &delta) {
    return std::max(mob.getSize().mWidth, 1.0f) > delta.x * delta.x + delta.z * delta.z;
}

void MoveControlKind::lookAlong(MobActor &mob, const Vector3f &delta, float length) {
    const Vector3f position = mob.getPosition();
    Vector3f aim(position.x + delta.x / length * 2.0f, LookControl::headOf(mob).y + delta.y / length,
                 position.z + delta.z / length * 2.0f);
    LookControl &lookControl = mob.getLookControl();
    if (lookControl.hasLookAt()) {
        const Vector3f from = lookControl.getLookAt();
        aim = Vector3f(from.x + (aim.x - from.x) * LOOK_EASING, from.y + (aim.y - from.y) * LOOK_EASING,
                       from.z + (aim.z - from.z) * LOOK_EASING);
    }
    lookControl.setLookAt(aim, LOOK_YAW_RATE, LOOK_PITCH_RATE);
}

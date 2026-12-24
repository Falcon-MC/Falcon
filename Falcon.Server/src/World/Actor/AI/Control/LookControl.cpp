#include "World/Actor/AI/Control/LookControl.h"

#include "Core/Math/MathConstants.h"
#include "Core/Math/VectorMath.h"
#include "Scripting/Binding/ScriptActorActions.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <cmath>

namespace {
    const float RADIANS_TO_DEGREES = 57.29577951308232f;
    // degrees a tick, with nothing to look at
    const float REST_RATE = 10.0f;
    // how far the head turns from the body
    const float MAX_HEAD_TURN = 75.0f;
    // from a player's eyes down to its head
    const float PLAYER_HEAD_DROP = 0.1f;

    Vector3f pointOf(const MobActor &mob, float ahead, float up) {
        const Vector3f &position = mob.getPosition();
        const ActorSize size = mob.getSize();
        const float yaw = mob.getRotation().z * MathConstants::DEGREES_TO_RADIANS_F;
        const float distance = ahead * size.mWidth;
        return Vector3f(position.x - distance * std::sin(yaw), position.y + up * size.mHeight,
                        position.z + distance * std::cos(yaw));
    }
}

void LookControl::setLookAt(const Vector3f &position, float yawRate, float pitchRate) {
    mLookAt = position;
    mYawRate = yawRate;
    mPitchRate = pitchRate;
    mHasLookAt = true;
}

void LookControl::setLookAt(const Actor &target, float yawRate, float pitchRate) {
    Vector3f position = target.getPosition();
    if (target.isPlayer() || target.hasKind<MobFlagComponent>())
        position.y = headOf(target).y;
    else
        position.y += ScriptRaycast::actorSize(target).mHeight * 0.5f;
    setLookAt(position, yawRate, pitchRate);
}

void LookControl::setWantedRotation(float pitch, float yaw, float yawRate, float pitchRate) {
    mWantedPitch = pitch;
    mWantedYaw = yaw;
    mYawRate = yawRate;
    mPitchRate = pitchRate;
    mHasWantedRotation = true;
}

void LookControl::clear() {
    mHasLookAt = false;
    mHasWantedRotation = false;
}

void LookControl::tick(MobActor &mob) {
    const Vector3f rotation = mob.getRotation();
    const float body = mob.getBodyRotation();
    // with nothing to look at, the head levels and comes back over the body
    float pitch = 0.0f;
    float yaw = body;
    float pitchRate = REST_RATE;
    float yawRate = REST_RATE;

    if (mHasLookAt || mHasWantedRotation) {
        pitchRate = mPitchRate < 0.0f ? mob.getMaxHeadPitch() : mPitchRate;
        yawRate = mYawRate;
    }
    if (mHasLookAt) {
        mHasLookAt = false;
        const MobOffsets offsets = mob.getOffsets();
        const Vector3f from = pointOf(mob, offsets.mBreathingAhead, offsets.mBreathingUp);
        pitch = pitchTowards(from, mLookAt);
        yaw = yawTowards(from, mLookAt);
    } else if (mHasWantedRotation) {
        mHasWantedRotation = false;
        pitch = mWantedPitch;
        yaw = mWantedYaw;
    }

    pitch = turnTowards(rotation.x, pitch, pitchRate);
    yaw = turnTowards(rotation.z, yaw, yawRate);
    const float turn = VectorMath::wrapDegrees(yaw - body);
    if (std::fabs(turn) > MAX_HEAD_TURN)
        yaw = body + std::copysign(MAX_HEAD_TURN, turn);
    mob.setLookRotation(pitch, yaw);
}

Vector3f LookControl::headOf(const Actor &actor) {
    if (const auto *player = dynamic_cast<const ServerPlayer *>(&actor)) {
        const Vector3f &position = player->getPosition();
        return Vector3f(position.x, position.y + ScriptActorActions::eyeHeight(*player) - PLAYER_HEAD_DROP, position.z);
    }
    // the game gives a head to mobs only: the other actors keep theirs at the feet
    const auto *mob = dynamic_cast<const MobActor *>(&actor);
    if (mob == nullptr)
        return actor.getPosition();
    const MobOffsets offsets = mob->getOffsets();
    return pointOf(*mob, offsets.mHeadAhead, offsets.mHeadUp);
}

float LookControl::turnTowards(float from, float to, float limit) {
    return from + std::clamp(VectorMath::wrapDegrees(to - from), -limit, limit);
}

float LookControl::yawTowards(const Vector3f &from, const Vector3f &to) {
    const float dx = to.x - from.x;
    const float dz = to.z - from.z;
    float yaw = std::atan2(-dx, dz) * RADIANS_TO_DEGREES;
    if (yaw < 0.0f)
        yaw += 360.0f;
    return yaw;
}

float LookControl::pitchTowards(const Vector3f &from, const Vector3f &to) {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float dz = to.z - from.z;
    const float horizontal = std::sqrt(dx * dx + dz * dz);
    if (horizontal == 0.0f && dy == 0.0f)
        return 0.0f;
    return -std::atan2(dy, horizontal) * RADIANS_TO_DEGREES;
}

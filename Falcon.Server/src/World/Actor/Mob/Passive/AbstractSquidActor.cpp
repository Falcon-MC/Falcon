#include "World/Actor/Mob/Passive/AbstractSquidActor.h"

#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <string>

namespace {
    // the viewers draw its ink
    const EntityEventType SQUID_INK = (EntityEventType) 15;
    const char *const BUBBLE_PARTICLE = "minecraft:squid_move_particle";

    const float SWIM_STEERING = 0.22f;
    const float TURN_SHARE = 0.1f;
    const float FALL_KEEP = 0.98f;
    const float RADIANS_TO_DEGREES = 57.29577951308232f;
    const float DEGREES_TO_RADIANS = 0.017453292f;

    const float BUBBLE_WAKE = 0.25f;
    const float BUBBLE_HEIGHT = 0.5f;
    const float BUBBLE_SPEED = 0.1f;

    float unit() {
        static std::mt19937 generator(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(generator);
    }

    std::string directionVariable(const Vector3f &direction) {
        char text[512];
        std::snprintf(text, sizeof(text),
                      "[{\"name\":\"variable.direction\",\"value\":{\"type\":\"member_array\",\"value\":["
                      "{\"name\":\".x\",\"value\":{\"type\":\"float\",\"value\":%.9g}},"
                      "{\"name\":\".y\",\"value\":{\"type\":\"float\",\"value\":%.9g}},"
                      "{\"name\":\".z\",\"value\":{\"type\":\"float\",\"value\":%.9g}}]}}]",
                      (double) direction.x, (double) direction.y, (double) direction.z);
        return text;
    }
}

void AbstractSquidActor::tickMovement(ServerNetworkHandler &owner) {
    PassiveActor::tickMovement(owner);
    _swim(owner);
}

void AbstractSquidActor::onDamaged(ServerNetworkHandler &owner, Actor *attacker) {
    PassiveActor::onDamaged(owner, attacker);
    if (attacker != nullptr)
        owner.broadcastActorEvent(*this, SQUID_INK);
}

void AbstractSquidActor::_swim(ServerNetworkHandler &owner) {
    const Vector3f motion = getMotion();
    if (!MobTravelSystem::liquidAround(owner.getLevelFor(*this), *this).water) {
        mSwimDirection.y = 0.0f;
        // it falls twice as hard as other mobs: the travel pulled it down already
        setMotion(Vector3f(0.0f, (motion.y - PhysicsComponent::DEFAULT_GRAVITY) * FALL_KEEP, 0.0f));
        _tilt(mSwimDirection);
        return;
    }

    const Vector3f swum(motion.x + (mSwimDirection.x - motion.x) * SWIM_STEERING,
                        motion.y + (mSwimDirection.y - motion.y) * SWIM_STEERING,
                        motion.z + (mSwimDirection.z - motion.z) * SWIM_STEERING);
    setMotion(swum);
    _tilt(swum);
    if (std::sqrt(swum.x * swum.x + swum.z * swum.z) > unit())
        _emitBubbles(owner);
}

void AbstractSquidActor::_tilt(const Vector3f &course) {
    // the game does not take the short way round
    const float body = getBodyRotation();
    const float yaw = body + (-std::atan2(course.x, course.z) * RADIANS_TO_DEGREES - body) * TURN_SHARE;
    const float horizontal = std::sqrt(course.x * course.x + course.z * course.z);
    mPitch += (-std::atan2(horizontal, course.y) * RADIANS_TO_DEGREES - mPitch) * TURN_SHARE;
    setRotation(Vector3f(mPitch, yaw, getRotation().z));
}

void AbstractSquidActor::_emitBubbles(ServerNetworkHandler &owner) {
    const Vector3f rotation = getRotation();
    const float pitch = rotation.x * DEGREES_TO_RADIANS;
    const float yaw = rotation.y * DEGREES_TO_RADIANS;
    const Vector3f view(-std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    const ActorSize size = getSize();
    // out of its body, away from where it goes
    const Vector3f wake((2.0f * unit() - 1.0f) * size.mWidth - view.x * BUBBLE_WAKE,
                        BUBBLE_HEIGHT - view.y * BUBBLE_WAKE + unit() * size.mHeight,
                        (2.0f * unit() - 1.0f) * size.mWidth - view.z * BUBBLE_WAKE);
    const float scale = BUBBLE_SPEED / std::sqrt(wake.x * wake.x + wake.y * wake.y + wake.z * wake.z);
    const std::string variables = directionVariable(Vector3f(wake.x * scale, wake.y * scale, wake.z * scale));

    Level &level = owner.getLevelFor(*this);
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (player.isSpawned() && owner.canPlayerSeeActor(player, *this))
            owner.spawnParticleEffect(level, BUBBLE_PARTICLE, getPosition(), &variables, &player);
    }
}

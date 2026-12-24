#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"
#include "Core/Math/Vector3f.h"

#include <memory>

class JumpControl;
class MobActor;
class MoveControl;
class ServerNetworkHandler;

// one minecraft:movement.* component: a tick turns the mob towards the wanted position and asks its travel for a
// speed; only the kinds that leave the ground write its motion
class MoveControlKind {
public:
    virtual ~MoveControlKind() = default;

    static std::shared_ptr<MoveControlKind> create(const EntityDefinitions::MovementControl &definition);

    virtual void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) = 0;

    // a mob that speeds up turns faster, up to twice its turn rate; one on top of the point keeps its yaw
    static float walkingYaw(const MobActor &mob, const MoveControl &control, const Vector3f &delta, float speed);

    // the speed grows by a tenth of the asked one per tick and drops over the last block of the path
    static float updatePace(const MobActor &mob, MoveControl &control, const Vector3f &wanted, float speed);

protected:
    // straight at the position, up and down too: how a mob without gravity or in a charge moves
    static void dash(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, const Vector3f &delta);

    static float yawOf(const Vector3f &direction);

    // the yaw alone: the body control brings the body after it
    static void turn(MobActor &mob, float yaw);

    // the yaw and the body, towards a direction and by at most maxTurn degrees
    static void face(MobActor &mob, const Vector3f &direction, float maxTurn);

    static void addMotion(MobActor &mob, float x, float y, float z);

    // from the middle and the bottom of the mob, or of what it rides
    static Vector3f offsetFromFeet(ServerNetworkHandler &owner, const MobActor &mob, const Vector3f &wanted);

    static bool isInWater(ServerNetworkHandler &owner, const MobActor &mob);

    // the travel pulls it down in water
    static bool sinks(ServerNetworkHandler &owner, const MobActor &mob);

    // close enough to a higher point to climb to it
    static bool isNextTo(const MobActor &mob, const Vector3f &delta);

    // a swimmer looks where it goes, an eighth of the way each tick when a goal already looks elsewhere
    static void lookAlong(MobActor &mob, const Vector3f &delta, float length);
};

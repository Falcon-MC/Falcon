#pragma once

#include "World/Actor/Movement/ActorCollisionSystem.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "Core/Math/Vector3f.h"

#include <random>

class Block;
class Level;
class MobActor;
class RideControlSystem;
class ServerActor;
class ServerNetworkHandler;

class ActorMovementSystem {
public:
    static void tick(ServerNetworkHandler &owner, ServerActor &actor);

private:
    friend class RideControlSystem;

    // the travel of what is no mob
    static void _travel(ServerNetworkHandler &owner, ServerActor &actor);

    // outside the world step a mount catches up with inputs of its rider: it only moves
    static void _travelMob(ServerNetworkHandler &owner, MobActor &mob, bool worldStep);

    // a block or a solid actor that comes to stand where the mob is pushes it out along its shallowest side; after two
    // moves inside, the mob stays there
    static void _pushOutOfShapes(Level &level, MobActor &mob, const AxisAlignedBB &start, float stepHeight, bool steps,
                                 AxisAlignedBB &box, ActorMoveResult &result);

    static void _finish(ServerNetworkHandler &owner, ServerActor &actor, const PhysicsComponent &physics,
                        float landingFallDistance);

    // what a bounce gives back; it leaves gravity the part of the tick after the contact
    static Vector3f _bounce(Level &level, const ServerActor &actor, const PhysicsComponent &physics,
                            const Vector3f &motion, const ActorMoveResult &result, float &gravity);

    static Vector3f _computeRestitution(Level &level, const ServerActor &actor, const Vector3f &velocity,
                                       const ActorMoveResult &result, float bounciness);

    static void _applyMovementFriction(Level &level, ServerActor &actor, const PhysicsComponent &physics);

    static std::mt19937 &_random();

    static const Block *_blockAt(Level &level, const Vector3f &position);

    static float _speedFactorBelow(Level &level, const ServerActor &actor);

    static void _syncMovement(ServerNetworkHandler &owner, ServerActor &actor);
};

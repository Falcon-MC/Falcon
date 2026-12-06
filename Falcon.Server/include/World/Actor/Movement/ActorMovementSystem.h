#pragma once

#include "World/Actor/Movement/ActorCollisionSystem.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "Core/Math/Vector3f.h"

#include <random>

class Block;
class Level;
class RideControlSystem;
class ServerActor;
class ServerNetworkHandler;

class ActorMovementSystem {
public:
    static void tick(ServerNetworkHandler &owner, ServerActor &actor);

private:
    friend class RideControlSystem;

    static void _travel(ServerNetworkHandler &owner, ServerActor &actor, bool worldStep);

    static Vector3f _computeRestitution(Level &level, const Vector3f &position, const Vector3f &velocity,
                                       const ActorMoveResult &result, float bounciness);

    static void _applyMovementFriction(Level &level, ServerActor &actor, const PhysicsComponent &physics);

    static std::mt19937 &_random();

    static const Block *_blockAt(Level &level, const Vector3f &position);

    static bool _isClimbing(Level &level, const ServerActor &actor, const PhysicsComponent &physics);

    static float _speedFactorBelow(Level &level, const ServerActor &actor);

    static void _syncMovement(ServerNetworkHandler &owner, ServerActor &actor);
};

#pragma once

#include "World/Actor/Movement/ActorCollisionSystem.h"
#include "World/Actor/Movement/PhysicsComponent.h"

class ServerActor;
struct LiquidContact;

class PostMoveTravelVelocitySystem {
public:
    static void apply(ServerActor &actor, const PhysicsComponent &physics, const AxisAlignedBB &box, Vector3f motion,
                      const ActorMoveResult &result, const LiquidContact &feet, float &landingFallDistance);

private:
    friend class ActorMovementSystem;

    static void _commitPosition(ServerActor &actor, const AxisAlignedBB &box);
    static void _resetCollisionMotion(ServerActor &actor, Vector3f motion, const ActorMoveResult &result);
    static float _updateFallDistance(ServerActor &actor, const PhysicsComponent &physics, const LiquidContact &feet,
                                     bool consumeLanding = true);
};

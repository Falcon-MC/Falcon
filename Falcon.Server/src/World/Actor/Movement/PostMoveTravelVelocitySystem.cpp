#include "World/Actor/Movement/PostMoveTravelVelocitySystem.h"

#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

void PostMoveTravelVelocitySystem::apply(ServerActor &actor, const PhysicsComponent &physics, const AxisAlignedBB &box,
                                         Vector3f motion, const ActorMoveResult &result, const LiquidContact &feet,
                                         float &landingFallDistance) {
    _commitPosition(actor, box);
    _resetCollisionMotion(actor, motion, result);
    landingFallDistance = _updateFallDistance(actor, physics, feet);
}

void PostMoveTravelVelocitySystem::_commitPosition(ServerActor &actor, const AxisAlignedBB &box) {
    // a box scaled around its middle starts above the feet: the feet stay where the full box would put them
    const float raised = actor.getSize().mHeight * (1.0f - actor.getCollisionScale()) * 0.5f;
    actor._movementState().mPosition =
            Vector3f((box.mMinX + box.mMaxX) * 0.5f, box.mMinY - raised, (box.mMinZ + box.mMaxZ) * 0.5f);
}

void PostMoveTravelVelocitySystem::_resetCollisionMotion(ServerActor &actor, Vector3f motion,
                                                         const ActorMoveResult &result) {
    if (result.mCollidedX)
        motion.x = 0.0f;
    if (result.mCollidedZ)
        motion.z = 0.0f;
    if (result.mCollidedY)
        motion.y = 0.0f;
    actor._movementState().mPositionDelta = motion;
    actor.setOnGround(result.mOnGround);
}

float PostMoveTravelVelocitySystem::_updateFallDistance(ServerActor &actor, const PhysicsComponent &physics,
                                                        const LiquidContact &feet, bool consumeLanding) {
    if (!physics.mHasGravity || feet.water || feet.bubble) {
        actor.resetFallDistance();
        return 0.0f;
    }

    const float y = actor.getPosition().y;
    if (!actor.isOnGround()) {
        if (y > actor.getHighestPosition())
            actor.setHighestPosition(y);
        actor.updateFallDistance();
        return 0.0f;
    }

    actor.updateFallDistance();
    if (!consumeLanding)
        return 0.0f;

    const float landingFallDistance = actor.getFallDistance();
    actor.resetFallDistance();
    return landingFallDistance;
}

#include "World/Actor/Movement/PostMoveTravelVelocitySystem.h"

#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

void PostMoveTravelVelocitySystem::apply(ServerActor &actor, const PhysicsComponent &physics, const AxisAlignedBB &box,
                                         Vector3f motion, const ActorMoveResult &result, const LiquidContact &feet,
                                         float &landingFallDistance) {
    landingFallDistance = 0.0f;
    // a box scaled around its middle starts above the feet: the feet stay where the full box would put them
    const float raised = actor.getSize().mHeight * (1.0f - actor.getCollisionScale()) * 0.5f;
    auto &state = actor._movementState();
    state.mPosition = Vector3f((box.mMinX + box.mMaxX) * 0.5f, box.mMinY - raised, (box.mMinZ + box.mMaxZ) * 0.5f);

    if (result.mCollidedX)
        motion.x = 0.0f;
    if (result.mCollidedY)
        motion.y = 0.0f;
    if (result.mCollidedZ)
        motion.z = 0.0f;
    state.mMotion = motion;
    actor.setOnGround(result.mOnGround);

    if (!physics.mHasGravity || feet.water || feet.bubble) {
        actor.resetFallDistance();
        return;
    }

    const float y = state.mPosition.y;
    if (!result.mOnGround) {
        if (y > actor.getHighestPosition())
            actor.setHighestPosition(y);
        actor.updateFallDistance();
        return;
    }

    actor.updateFallDistance();
    landingFallDistance = actor.getFallDistance();
    actor.resetFallDistance();
}

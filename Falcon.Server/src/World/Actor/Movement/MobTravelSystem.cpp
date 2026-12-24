#include "World/Actor/Movement/MobTravelSystem.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

#include <algorithm>
#include <cmath>

namespace {
    const float DEGREES_TO_RADIANS = 0.017453292f;
    const float MIN_INTENT_SQUARED = 1.0e-4f;
    // a 0.6 block with the mob air drag: the ground a speed is given for
    const float REFERENCE_FRICTION = 0.54600006f;
}

void MobTravelSystem::accelerate(Level &level, MobActor &mob, const PhysicsComponent &physics,
                                 const LiquidContact &feet, Vector3f &motion) {
    const Vector3f asked = mob.getLocalMoveVelocity();
    const Vector3f intent(asked.x * INTENT_KEEP, asked.y * INTENT_KEEP, asked.z * INTENT_KEEP);
    mob.setLocalMoveVelocity(intent.x, intent.y, intent.z);
    if (intent.x * intent.x + intent.y * intent.y + intent.z * intent.z < MIN_INTENT_SQUARED)
        return;

    moveRelative(motion, intent, _speed(level, mob, physics, feet), mob.getRotation().y);
}

void MobTravelSystem::moveRelative(Vector3f &motion, const Vector3f &intent, float speed, float yawDegrees) {
    const float lengthSquared = intent.x * intent.x + intent.y * intent.y + intent.z * intent.z;
    if (lengthSquared < MIN_INTENT_SQUARED)
        return;

    const float scale = speed / std::max(1.0f, std::sqrt(lengthSquared));
    const float side = intent.x * scale;
    const float forward = intent.z * scale;
    const float yaw = yawDegrees * DEGREES_TO_RADIANS;
    const float sine = std::sin(yaw);
    const float cosine = std::cos(yaw);
    motion.x += side * cosine - forward * sine;
    motion.y += intent.y * scale;
    motion.z += side * sine + forward * cosine;
}

float MobTravelSystem::groundSpeed(Level &level, const MobActor &mob) {
    const Vector3f position = mob.getPosition();
    const Block *ground = MovementPhysics::blockAt(level, position.x, position.y - MovementPhysics::GROUND_PROBE_DEPTH,
                                                   position.z);
    if (ground == nullptr)
        return mob.getTravelSpeed();

    // TODO: soul speed boots lift the soul sand penalty
    const float friction =
            ground->getFrictionFactor() * ground->getAccelerationFrictionMultiplier() * MovementPhysics::AIR_FRICTION;
    if (friction == 0.0f)
        return mob.getTravelSpeed();
    const float ratio = REFERENCE_FRICTION / friction;
    return mob.getTravelSpeed() * (ratio * ratio * ratio);
}

float MobTravelSystem::_speed(Level &level, const MobActor &mob, const PhysicsComponent &physics,
                              const LiquidContact &feet) {
    if (feet.water)
        return physics.mUnderwaterSpeed;
    if (feet.lava)
        return physics.mLavaSpeed;
    return mob.isOnGround() ? groundSpeed(level, mob) : physics.mAirSpeed;
}

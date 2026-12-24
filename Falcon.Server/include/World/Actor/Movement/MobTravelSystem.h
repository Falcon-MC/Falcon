#pragma once

#include "Core/Math/Vector3f.h"

class Level;
class MobActor;
struct LiquidContact;
struct PhysicsComponent;

// turns what a mob's controls ask for into motion
class MobTravelSystem {
public:
    static constexpr float INTENT_KEEP = 0.98f;

    // the local velocity loses 2% on every tick, then pushes the mob along its yaw at the speed of its medium
    static void accelerate(Level &level, MobActor &mob, const PhysicsComponent &physics, const LiquidContact &feet,
                           Vector3f &motion);

    // intent: x to the left, y up, z forward; beyond a length of 1 only its direction counts
    static void moveRelative(Vector3f &motion, const Vector3f &intent, float speed, float yawDegrees);

    // the asked speed on this ground: a slippery block gives less, soul sand less again
    static float groundSpeed(Level &level, const MobActor &mob);

private:
    static float _speed(Level &level, const MobActor &mob, const PhysicsComponent &physics, const LiquidContact &feet);
};

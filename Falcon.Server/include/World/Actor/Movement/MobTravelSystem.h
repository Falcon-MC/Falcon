#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

class Level;
class MobActor;
class ServerActor;
class ServerNetworkHandler;
struct BuoyancyContact;
struct PhysicsComponent;

// a float navigation, and a swim navigation on its path, move the mob by its motion alone
enum class MobTravelKind { Standard, Float, Swim };

// where a mob stands when its travel starts: it keeps these for the whole tick
struct MobTravel {
    MobTravelKind mKind = MobTravelKind::Standard;
    LiquidContact mLiquid;
    AxisAlignedBB mStart;
    // water comes before lava, a liquid before the ground
    bool mInWater = false;
    bool mInLava = false;
    // in lava with navigation can_walk_in_lava
    bool mLavaWalking = false;
    bool mGrounded = false;
    // of the block under the mob, 1 in the air
    float mFriction = 1.0f;
};

// a mob's motion from one tick to the next, in the game's order
class MobTravelSystem {
public:
    static constexpr float INTENT_KEEP = 0.98f;

    static MobTravel sense(Level &level, const MobActor &mob, const PhysicsComponent &physics);

    static LiquidContact liquidAround(Level &level, const MobActor &mob);

    // pulled down in a liquid; without navigation can_sink, only with air half its height above or below its feet
    static bool sinks(Level &level, const MobActor &mob);

    // currents, the jump asked, then the push of what the controls ask for
    static void beforeMove(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                           Vector3f &motion);

    // drags, gravity and friction; gravity is the pull of this tick on the ground and in the air
    static void afterMove(ServerNetworkHandler &owner, MobActor &mob, const PhysicsComponent &physics,
                          const MobTravel &travel, const BuoyancyContact &buoyancy, float gravity, Vector3f &motion);

    // intent: x to the left, y up, z forward; beyond a length of 1 only its direction counts
    static void moveRelative(Vector3f &motion, const Vector3f &intent, float speed, float yawDegrees);

    // the asked speed on this ground: a slippery block gives less, soul sand less again
    static float groundSpeed(Level &level, const MobActor &mob);

    // on a ladder, or against a wall its navigation climbs
    static bool isClimbing(Level &level, const ServerActor &actor, const PhysicsComponent &physics);

private:
    static void _updateSoulSpeed(Level &level, MobActor &mob);

    static void _pushByLiquid(Level &level, const MobTravel &travel, Vector3f &motion);

    static void _jump(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                      Vector3f &motion);

    static void _accelerate(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                            Vector3f &motion);

    static float _speed(Level &level, const MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel);

    static void _applyVertical(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                               bool climbs, float gravity, Vector3f &motion);

    static float _pull(Level &level, MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                       float gravity, const Vector3f &motion);

    static void _applyFriction(const MobActor &mob, const PhysicsComponent &physics, const MobTravel &travel,
                               Vector3f &motion);

    static void _climbOutOfLiquid(Level &level, const MobActor &mob, const MobTravel &travel, Vector3f &motion);

    static void _slowOnSoftGround(Level &level, const MobActor &mob, Vector3f &motion);
};

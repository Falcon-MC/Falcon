#pragma once

#include "Core/Math/Vector3f.h"

// what the ride code keeps on a mount from one step to the next; the game has no component for it
struct RideControlState {
    // on this tick its rider moves it, not its own controls
    bool mSteered = false;
    // x to the left, y up, z forward: what the travel of this tick goes by
    Vector3f mIntent;
    // where the rider last looked: a dash can go there
    float mRiderPitch = 0.0f;
    float mRiderYaw = 0.0f;
};

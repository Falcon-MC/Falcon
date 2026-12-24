#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>

// the input of the rider in control, as its vehicle takes it: there from the packet to the travel that uses it
struct VehicleInputIntentComponent {
    int64_t mRiderId = 0;
    // false while a boat still waits for the input of the round
    bool mReceived = false;
    // x to the left, z forward, never longer than 1
    Vector3f mMove;
    float mPitch = 0.0f;
    float mYaw = 0.0f;
    bool mJumpHeld = false;
    bool mSprinting = false;
    // a boat follows the place its rider predicted, on the rider's clock
    Vector3f mFeetPosition;
    int64_t mClientTick = 0;
};

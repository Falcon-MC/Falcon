#pragma once

#include "Core/Math/Vector3f.h"

// what a client held down on an input
struct HeldKeys {
    float mSideways = 0.0f;
    float mForward = 0.0f;
    Vector3f mRotation;
    bool mSprinting = false;
    bool mJumping = false;
    bool mSneaking = false;
    // swimming down
    bool mSinking = false;
};

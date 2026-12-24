#pragma once

#include <cstdint>

// how far a rider has charged the jump or the dash of its mount
struct JumpRidingScaleComponent {
    float mScale = 0.0f;
    // held for that long, below 0 for a while after a release; the game keeps these two with its other input state
    int32_t mTicks = 0;
    bool mHeld = false;
};

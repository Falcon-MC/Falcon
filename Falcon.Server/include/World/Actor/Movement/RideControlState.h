#pragma once

#include <cstdint>

struct RiderInput {
    float mStrafe = 0.0f;
    float mForward = 0.0f;
    float mRawStrafe = 0.0f;
    float mRawForward = 0.0f;
    float mYaw = 0.0f;
    float mPitch = 0.0f;
    bool mJumpHeld = false;
    bool mSprinting = false;
    bool mReceived = false;
};

struct RideControlState {
    RiderInput mInput;
    // on this tick its rider moves it, not its own controls
    bool mSteered = false;
    int32_t mJumpChargeTicks = -1;
    int32_t mDashChargeTicks = -1;
    bool mWaterDashStartedInWater = false;
    int64_t mDashCooldownEndTick = -1;
    int64_t mJumpTick = -1;
    int32_t mRearingTicks = 0;
    int32_t mBoostTicks = 0;
    float mBoostMultiplier = 1.0f;
    bool mWasOnSlipperyGround = false;
    int32_t mSlipperyGraceTicks = 0;
    float mSlipperyEntrySpeed = 0.0f;
};

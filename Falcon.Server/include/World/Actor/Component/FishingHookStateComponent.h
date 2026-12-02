#pragma once

#include <cstdint>
#include <memory>

struct FishingHookState {
    bool mExpired = false;
    bool mInGround = false;
    int64_t mHookedUniqueId = 0;
    int64_t mAnglerUniqueId = 0;
    int32_t mTimeUntilLured = 0;
    int32_t mTimeUntilHooked = 0;
    int32_t mNibble = 0;
    float mFishAngle = 0.0f;
    float mBobTime = 0.0f;
};

struct FishingHookStateComponent {
    // The hook can transfer while a fishing callback runs.
    std::shared_ptr<FishingHookState> mState;
};

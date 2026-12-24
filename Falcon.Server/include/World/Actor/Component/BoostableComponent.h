#pragma once

#include <cstdint>

// present while a pig or a strider runs from the boost item of its rider
struct BoostableComponent {
    int32_t mTicks = 0;
    int32_t mDuration = 0;
    // added to the movement attribute, in shares of it
    float mSpeedMultiplier = 0.0f;
};

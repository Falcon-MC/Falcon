#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

struct LookedAtComponent {
    const json::Value *mSource = nullptr;
    int32_t mCooldown = 0;
    // the ticks in a row something looked at the mob, whoever it was
    int32_t mLookTicks = 0;
};

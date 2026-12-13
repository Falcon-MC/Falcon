#pragma once

#include <cstdint>
#include <unordered_map>

namespace json {
    struct Value;
}

struct LookedAtComponent {
    const json::Value *mSource = nullptr;
    int64_t mNextScanTick = 0;
    bool mStopped = false;
    std::unordered_map<uint64_t, int32_t> mLookTicks;
};

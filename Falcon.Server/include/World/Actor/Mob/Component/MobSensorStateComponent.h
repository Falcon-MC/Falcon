#pragma once

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace json {
    struct Value;
}

struct MobLookedAtState {
    const json::Value *mSource = nullptr;
    int64_t mNextScanTick = 0;
    bool mStopped = false;
    std::unordered_map<uint64_t, int32_t> mLookTicks;
};

struct MobSensorStateComponent {
    std::vector<int32_t> mEntityCooldowns;
    bool mTargetOutsideRange = false;
    bool mTargetSeenInsideRange = false;
    std::optional<MobLookedAtState> mLookedAt;
};

#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace json {
    struct Value;
}

// present while minecraft:area_attack is active
struct AreaAttackComponent {
    const json::Value *mSource = nullptr;
    float mRange = 0.2f;
    float mDamage = 2.0f;
    int64_t mCooldownTicks = 0;
    std::string mCause;
    std::string mDeathMessageKey;
    bool mSelfAsSource = false;
    const json::Value *mFilter = nullptr;
    // per target, the tick it can be hurt again
    std::unordered_map<int64_t, int64_t> mCooldowns;
};

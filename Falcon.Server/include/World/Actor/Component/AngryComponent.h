#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

// present while minecraft:angry is active; its settings stay in the entity definition
struct AngryComponent {
    const json::Value *mSource = nullptr;
    // ticks left, negative for an anger that only ends with its target
    int32_t mDuration = 0;
    // broadcast_anger calls the others once
    bool mHasBroadcast = false;
    int64_t mNextSoundTick = 0;
};

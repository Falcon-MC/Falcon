#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

// present while minecraft:drying_out_timer is active; its settings stay in the entity definition
struct DryingOutTimerComponent {
    // water or rain stops it for good, until its component group comes back
    enum class State : uint8_t { Drying, Dried, Stopped };

    const json::Value *mSource = nullptr;
    int32_t mTicks = 0;
    State mState = State::Drying;
};

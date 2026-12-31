#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

// present while the mob celebrates; the settings stay in the entity definition
struct CelebrateHuntComponent {
    const json::Value *mSource = nullptr;
    int32_t mTicks = 0;
    int32_t mSoundTicks = 0;
};

#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

// present while minecraft:transformation is active; its settings stay in the entity definition
struct TransformationComponent {
    const json::Value *mSource = nullptr;
    int32_t mTicks = 0;
};

#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <optional>

struct GrowsCropComponent {
    static constexpr bool in_place_delete = true;

    int32_t mCharges = 0;
    float mChance = 0.0f;
    // the plant grown last: never the same twice in a row
    std::optional<Vector3i> mLastCrop;
};

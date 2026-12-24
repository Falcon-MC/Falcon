#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>

// present while the mob remembers the block something last disturbed it from
struct SuspectTrackingComponent {
    Vector3i mPosition;
    int64_t mTick = 0;
};

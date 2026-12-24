#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>

// the BreakingObstruction flag says whether the mob is at it now
struct BreakDoorAnnotationComponent {
    // the runtime id of the mob's target: another one starts the door over
    uint64_t mTargetId = 0;
    int32_t mElapsedTicks = 0;
    Vector3i mDoor;
    bool mHasDoor = false;
    // the point of the path the mob was going to on the previous tick
    int64_t mPoint = -1;
};

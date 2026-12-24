#pragma once

#include "Core/Math/Vector3f.h"

struct StateVectorComponent {
    static constexpr bool in_place_delete = true;

    Vector3f mPosition;
    // the motion: what the next move adds to the position
    Vector3f mPositionDelta;
    // where the last tick left it
    Vector3f mPreviousPosition;
};

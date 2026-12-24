#pragma once

#include "Core/Math/Vector3f.h"

// points of an actor from its feet, for a head turned to 0: y up, z ahead
struct OffsetsComponent {
    static constexpr bool in_place_delete = true;

    Vector3f mHead;
    Vector3f mBreathing;
};

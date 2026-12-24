#pragma once

#include "Core/Math/Vector3f.h"

// what a mob asks of its next travel, relative to its yaw: x to the side, y up, z forward
struct LocalMoveVelocityComponent {
    static constexpr bool in_place_delete = true;

    Vector3f mValue;
};

#pragma once

#include "Core/Math/Vector3f.h"

struct ActorRotationComponent {
    static constexpr bool in_place_delete = true;

    // x pitch, y yaw, in degrees
    Vector2f mRotationDegree;
};

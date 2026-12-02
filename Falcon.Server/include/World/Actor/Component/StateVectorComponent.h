#pragma once

#include "Core/Math/Vector3f.h"

struct StateVectorComponent {
    // a facade can hold a reference while other actors leave the level
    static constexpr bool in_place_delete = true;

    Vector3f mPosition;
    Vector3f mMotion;
};

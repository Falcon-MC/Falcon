#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>

struct PushActorsRequestComponent {
    int64_t mTick;
    Vector3f mPosition;
};

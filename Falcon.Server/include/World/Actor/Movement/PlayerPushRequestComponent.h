#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>

struct PlayerPushRequestComponent {
    int64_t mTick;
    Vector3f mPosition;
};

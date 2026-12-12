#pragma once

#include <cstdint>
#include "Core/Math/Vector3f.h"

// the player movement simulation's own state; the actor's is StateVectorComponent
struct SimulatedStateVector {
    Vector3f start;
    Vector3f simulated;
    Vector3f velocity;
    bool onGround = false;
    int32_t jumpDelay = 0;
};

#pragma once

#include "Core/Math/Vector3f.h"

// present while a block slows the actor's next move: cobweb, sweet berry bush, powder snow
struct BlockMovementSlowdownMultiplierComponent {
    Vector3f mMultiplier;
};

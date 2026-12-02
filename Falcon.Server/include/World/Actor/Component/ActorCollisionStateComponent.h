#pragma once

#include "Core/Math/Vector3f.h"

struct ActorCollisionStateComponent {
    static constexpr bool in_place_delete = true;

    Vector3f mStuckMultiplier;
    float mFallDistance = 0.0f;
    float mHighestPosition = 0.0f;
    bool mOnGround = false;
    bool mHorizontalCollision = false;
    bool mStuck = false;
};

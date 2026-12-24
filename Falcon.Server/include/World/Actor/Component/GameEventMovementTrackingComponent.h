#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>

struct MovementTracking;

// what an actor's movement has added up to: a step, a swim stroke or a flap is due once it passes mNextStep
struct GameEventMovementTrackingComponent {
    int64_t mNextFlapTick = 0;
    Vector3f mLast;
    float mDistance = 0.0f;
    float mNextStep = 0.0f;
    bool mStarted = false;
    // the actor type's settings, looked up once when the tracking starts; the game copies them here
    const MovementTracking *mTracking = nullptr;
};

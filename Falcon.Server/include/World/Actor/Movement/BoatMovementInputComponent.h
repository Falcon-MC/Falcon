#pragma once

#include "Core/Math/Vector3f.h"

#include <array>
#include <cstdint>

struct BoatPaddleInput {
    bool mAnalog = true;
    std::array<bool, 2> mPressed{};
    std::array<float, 2> mAnalogForce{};
};

struct BoatMovementInputComponent {
    int64_t mRiderId;
    bool mReceived = false;
    BoatPaddleInput mPaddles;
    Vector3f mFeetPosition;
    float mYaw = 0.0f;
    int64_t mClientTick = 0;
};

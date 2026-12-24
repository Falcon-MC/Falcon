#pragma once

#include <array>
#include <cstdint>

// the two paddles of a boat, left then right
struct BoatPaddleComponent {
    static constexpr bool in_place_delete = true;

    struct Paddle {
        int64_t mReleaseTick = -1;
        int64_t mPressTick = -1;
        // how far it has rowed: what its viewers draw it from
        float mTime = 0.0f;
        float mForce = 0.0f;
    };

    std::array<Paddle, 2> mPaddles;
    // the touch buttons press each one; any other input pushes them by the move vector of the rider
    bool mAnalog = true;
    std::array<bool, 2> mPressed{};
    std::array<float, 2> mAnalogForce{};
    int64_t mTick = 0;
};

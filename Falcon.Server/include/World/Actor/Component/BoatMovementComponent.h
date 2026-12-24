#pragma once

#include <cstdint>

// how a boat moves on from one tick to the next
struct BoatMovementComponent {
    static constexpr bool in_place_delete = true;

    float mAngularVelocity = 0.0f;
    // it cannot be steered: over a bubble column, or out of water and off the ground
    bool mOutOfControl = true;
    int32_t mSubmergedTicks = 0;
};

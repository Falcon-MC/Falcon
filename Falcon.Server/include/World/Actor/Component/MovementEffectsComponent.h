#pragma once

#include <array>
#include <cstdint>

// the boosts a player moves with, one per MovementEffectType; the game counts a duration down, the client ticks of the
// first and the last boosted inputs are kept here: an input the server drops counts too
struct MovementEffectsComponent {
    struct Effect {
        int64_t mFirstTick = 0;
        int64_t mLastTick = -1;
    };

    std::array<Effect, 3> mEffects;
};

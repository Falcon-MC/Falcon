#pragma once

#include <cstdint>

// on a player that brushed: past this tick, brushing sounds again
struct BrushEffectsCooldownComponent {
    int64_t mTick = 0;
};

#pragma once

#include <cstdint>

// the looks around of a shulker; the events come from minecraft:peek
struct PeekComponent {
    bool mHadTarget = false;
    int32_t mPeekDuration = 0;
};

#pragma once

#include <cstdint>

// per tick: the last actor whose box pushed the mob; its goals read it, then it goes
struct PushedByComponent {
    int64_t mPusherId = 0;
};

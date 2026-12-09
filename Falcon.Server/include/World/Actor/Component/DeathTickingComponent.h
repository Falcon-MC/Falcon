#pragma once

#include <cstdint>

// present from the actor's first tick dead
struct DeathTickingComponent {
    int32_t mDeathTicks = 0;
};

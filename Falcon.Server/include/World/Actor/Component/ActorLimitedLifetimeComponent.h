#pragma once

#include <cstdint>

// present on an actor with a limited life, such as a summoned one; the actor goes when it reaches 0
struct ActorLimitedLifetimeComponent {
    int32_t mTicksLeft = 0;
};

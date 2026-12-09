#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <cstdint>

struct TimerComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    // the world tick the timer fires at
    int64_t mStamp = 0;
    bool mExecuted = false;
    // read from a save: the stamp survives the definition's timer starting again
    bool mLoaded = false;
};

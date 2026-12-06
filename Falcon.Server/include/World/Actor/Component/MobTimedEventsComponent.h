#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

struct MobTimerComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    int64_t mStamp = 0;
    bool mExecuted = false;
    bool mLoaded = false;
};

struct MobSchedulerComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    int32_t mScheduledEvent = -1;
};

struct MobAttackCooldownComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    int32_t mTicksRemaining = 0;
};

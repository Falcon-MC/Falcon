#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

struct DamageOverTimeComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    int32_t mHurtCountdown = 0;
};

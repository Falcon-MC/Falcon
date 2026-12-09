#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <cstdint>

struct AttackCooldownComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    int32_t mTicksRemaining = 0;
};

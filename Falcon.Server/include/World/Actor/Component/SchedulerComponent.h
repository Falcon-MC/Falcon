#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <cstdint>

struct SchedulerComponent {
    const EntityDefinitions::Component *mSource = nullptr;
    // the last event that fired while its filters still hold; -1 for none
    int32_t mScheduledEvent = -1;
};

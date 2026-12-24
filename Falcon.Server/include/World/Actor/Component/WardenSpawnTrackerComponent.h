#pragma once

#include "World/Actor/Player/WardenSpawnTracker.h"

struct WardenSpawnTrackerComponent {
    static constexpr bool in_place_delete = true;

    WardenSpawnTracker mTracker;
};

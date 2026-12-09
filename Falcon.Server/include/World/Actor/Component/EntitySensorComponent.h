#pragma once

#include <cstdint>
#include <vector>

struct EntitySensorComponent {
    std::vector<int32_t> mEntityCooldowns;
    bool mTargetOutsideRange = false;
    bool mTargetSeenInsideRange = false;
};

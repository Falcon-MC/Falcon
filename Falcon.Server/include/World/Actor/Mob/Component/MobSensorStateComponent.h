#pragma once

#include <cstdint>
#include <vector>

struct MobSensorStateComponent {
    std::vector<int32_t> mEntityCooldowns;
    bool mTargetOutsideRange = false;
    bool mTargetSeenInsideRange = false;
};

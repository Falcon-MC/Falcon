#pragma once

#include <cstdint>
#include <vector>

struct EntitySensorComponent {
    std::vector<int32_t> mEntityCooldowns;
    // minecraft:target_nearby_sensor: what it measured on its previous tick
    bool mTargetInsideRange = false;
    bool mTargetOutsideRange = false;
    bool mTargetSeen = false;
};

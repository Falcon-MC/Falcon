#pragma once

#include <cstdint>
#include <vector>

struct EntitySensorComponent {
    // per subsensor, the ticks before it looks around again
    std::vector<int32_t> mEntityCooldowns;
};

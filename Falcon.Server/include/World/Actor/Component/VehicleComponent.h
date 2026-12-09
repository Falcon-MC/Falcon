#pragma once

#include <cstdint>
#include <vector>

// present while the actor carries passengers
struct VehicleComponent {
    // unique ids, the controlling rider first
    std::vector<int64_t> mPassengers;
};

#pragma once

#include <cstdint>

// present while the actor rides
struct PassengerComponent {
    // the unique id of the vehicle ridden
    int64_t mVehicleId = 0;
};

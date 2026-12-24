#pragma once

#include <cstdint>

// the vehicle a mob got out of, until it no longer touches it: it does not climb in again meanwhile
struct RidingPrevIDComponent {
    int64_t mVehicleId = 0;
};

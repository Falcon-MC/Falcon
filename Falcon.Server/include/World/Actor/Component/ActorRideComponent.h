#pragma once

#include <cstdint>
#include <memory>
#include <vector>

struct ActorRideComponent {
    struct State {
        int64_t mVehicleId = 0;
        std::vector<int64_t> mPassengers;
    };

    std::shared_ptr<State> mState;
};

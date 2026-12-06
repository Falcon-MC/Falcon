#pragma once

#include <cstdint>
#include <memory>

struct ActorLifetimeComponent {
    struct State {
        int32_t mLifetimeTicks = 0;
        // A negative value means there is no limited lifetime.
        int32_t mLimitedLifeTicks = -1;
        int32_t mDeathTicks = 0;
    };

    std::shared_ptr<State> mState;
};

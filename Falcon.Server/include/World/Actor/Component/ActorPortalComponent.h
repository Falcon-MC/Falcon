#pragma once

#include <cstdint>
#include <memory>

struct NetherPortalSearch;

struct ActorPortalComponent {
    struct State {
        std::shared_ptr<NetherPortalSearch> mSearch;
        int64_t mLastContactTick = -1;
        int32_t mCooldown = 0;
        int32_t mContactTicks = 0;
    };

    std::shared_ptr<State> mState;
};

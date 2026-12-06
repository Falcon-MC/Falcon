#pragma once

#include <cstdint>
#include <string>

struct MobTamingStateComponent {
    static constexpr bool in_place_delete = true;
    static constexpr int64_t NO_OWNER = -1;

    int64_t mOwnerId = NO_OWNER;
    std::string mLegacyOwnerName;
    bool mOwnerless = false;
    int64_t mSyncedOwnerId = NO_OWNER;
    bool mSitting = false;
    int32_t mTemper = 0;
};

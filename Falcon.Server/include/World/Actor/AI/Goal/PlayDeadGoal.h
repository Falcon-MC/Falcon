#pragma once

#include "World/Actor/AI/Goal/Goal.h"

#include <memory>
#include <string>
#include <vector>

namespace json {
    struct Value;
}

class PlayDeadGoal : public Goal {
public:
    struct Settings {
        std::vector<std::string> mDamageCauses;
        std::shared_ptr<json::Value> mFilters;
        int32_t mDuration = 0;
        int32_t mForceBelowHealth = 0;
        int32_t mMinDamage = 0;
        int32_t mMaxDamage = 0;
        float mChance = 0.0f;
        bool mRegeneration = false;
    };

    explicit PlayDeadGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Settings mSettings;
    uint32_t mLastHurtCount = 0;
    int64_t mEndTick = 0;
};

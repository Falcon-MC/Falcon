#pragma once

#include "World/Actor/AI/Goal/NearestAttackableTargetGoal.h"

class SwimWithEntityGoal final : public Goal {
public:
    struct Settings {
        float mSuccessRate = 0.1f;
        float mChanceToStop = 0.0333f;
        int32_t mCheckInterval = 10;
        float mCatchUpDistance = 12.0f;
        float mMatchDirectionDistance = 2.0f;
        float mCatchUpMultiplier = 2.5f;
        float mSpeedMultiplier = 1.5f;
        float mSearchRange = 20.0f;
        float mStopDistance = 5.0f;
        std::vector<NearestAttackableTargetGoal::Entry> mEntries;
    };

    explicit SwimWithEntityGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Settings mSettings;
    int64_t mCompanion = 0;
    int32_t mUntilCheck = 0;
    bool mMatchingDirection = false;
};

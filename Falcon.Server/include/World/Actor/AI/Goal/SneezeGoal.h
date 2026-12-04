#pragma once

#include "World/Actor/AI/Goal/NearestAttackableTargetGoal.h"

class SneezeGoal final : public Goal {
public:
    struct Settings {
        float mProbability = 0.02f;
        float mDropChance = 1.0f;
        float mRadius = 0.0f;
        int32_t mPrepareTicks = 20;
        int32_t mCooldown = 0;
        std::string mPrepareSound;
        std::string mSound;
        std::string mLootTable;
        std::vector<NearestAttackableTargetGoal::Entry> mAffected;
    };

    explicit SneezeGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Settings mSettings;
    int32_t mRemaining = 0;
    int64_t mNextUse = 0;
};

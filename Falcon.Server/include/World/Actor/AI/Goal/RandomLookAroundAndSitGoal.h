#pragma once

#include "World/Actor/AI/Goal/Goal.h"

class RandomLookAroundAndSitGoal final : public Goal {
public:
    struct Settings {
        float mProbability = 0.02f;
        float mMinAngle = -180.0f;
        float mMaxAngle = 180.0f;
        int32_t mMinLookCount = 1;
        int32_t mMaxLookCount = 2;
        int32_t mMinLookTime = 20;
        int32_t mMaxLookTime = 40;
        int32_t mCooldown = 0;
        bool mContinueIfLeashed = false;
        bool mResumeSitting = false;
    };

    explicit RandomLookAroundAndSitGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _canSit(ServerNetworkHandler &owner, MobActor &mob) const;

    Settings mSettings;
    float mFacing = 0.0f;
    float mOffsetX = 0.0f;
    float mOffsetZ = 0.0f;
    int32_t mLooksRemaining = 0;
    int32_t mLookTime = 0;
    int64_t mNextUseTick = 0;
};

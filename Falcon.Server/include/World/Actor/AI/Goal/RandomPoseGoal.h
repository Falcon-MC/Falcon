#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/ActorFlags.h"

class RandomPoseGoal final : public Goal {
public:
    RandomPoseGoal(ActorFlag flag, float startChance, float stopChance, int32_t minimumTicks, int32_t cooldown);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _canRest(ServerNetworkHandler &owner, MobActor &mob) const;
    ActorFlag mFlag;
    float mStartChance;
    float mStopChance;
    int32_t mMinimumTicks;
    int32_t mCooldown;
    int64_t mNextUse = 0;
    int64_t mEarliestStop = 0;
};

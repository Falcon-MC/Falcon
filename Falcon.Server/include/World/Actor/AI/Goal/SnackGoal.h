#pragma once

#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/AI/Goal/Goal.h"

class ItemActor;

class SnackGoal final : public Goal {
public:
    SnackGoal(BehaviorItems items, float speed, int32_t minCooldown, int32_t maxCooldown, float stopChance);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _canSnack(ServerNetworkHandler &owner, MobActor &mob) const;
    ItemActor *_findItem(ServerNetworkHandler &owner, MobActor &mob) const;
    ItemActor *_currentItem(ServerNetworkHandler &owner, MobActor &mob) const;
    void _syncEatingCounter(ServerNetworkHandler &owner, MobActor &mob) const;

    BehaviorItems mItems;
    float mSpeed;
    int32_t mMinCooldown;
    int32_t mMaxCooldown;
    float mStopChance;
    int32_t mEatingTicks = 0;
    int32_t mUntilRepath = 0;
    int64_t mNextUse = 0;
    uint64_t mItemRuntimeId = 0;
    bool mFinished = false;
};

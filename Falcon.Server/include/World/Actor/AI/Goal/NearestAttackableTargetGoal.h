#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "Core/Json/Json.h"

#include <cstdint>
#include <memory>
#include <vector>

class Actor;

class NearestAttackableTargetGoal : public Goal {
public:
    struct Entry {
        CompiledEntityFilter mFilters;
        float mMaxDistance = 0.0f;
        // -1 inherits the goal's must_see, otherwise 0 or 1
        int8_t mMustSee = -1;
    };

    struct Sight {
        bool mMustSee = false;
        int32_t mForgetTicks = 0;
        bool mReselect = false;
        // of the range, for a target that sneaks and for one an effect makes invisible
        float mSneakMultiplier = 0.8f;
        float mInvisibleMultiplier = 0.7f;
    };

    // how often a mob without a target looks for one
    struct Search {
        int32_t mScanInterval = 10;
        // set, the mob looks on one tick in that many, drawn each tick, and not at the scan interval
        int32_t mAttackInterval = 0;
        // that a search is made at all when it is due
        float mProbability = 1.0f;
    };

    NearestAttackableTargetGoal(float range, std::vector<Entry> entries, Search search, Sight sight);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Actor *_findNearest(ServerNetworkHandler &owner, MobActor &mob) const;

    bool _matches(ServerNetworkHandler &owner, MobActor &mob, const Actor &candidate) const;

    // how much of the range the target is noticed from, squared
    float _visibilitySquared(const MobActor &mob, const Actor &candidate) const;

    bool _mustSee(ServerNetworkHandler &owner, MobActor &mob, const Actor &target) const;

    bool _scanDue(const ServerNetworkHandler &owner, const MobActor &mob);

    bool _drawsSearch() const;

    bool _keepsTarget(ServerNetworkHandler &owner, MobActor &mob);

    void _resolveSight(ServerNetworkHandler &owner, MobActor &mob, const Actor &target);

    float mRangeSquared;
    Search mSearch;
    // negative until the first tick asks
    int32_t mTicksUntilScan = -1;
    // set by canUse, consumed by start in the same selection: the scan runs once
    uint64_t mFoundTargetRuntimeId = 0;
    float mMaxRangeSquared;
    std::vector<Entry> mEntries;
    Sight mSight;
    bool mUsesSight = false;
    // the current target's sight rule, resolved once per target
    uint64_t mSightTargetId = 0;
    bool mTargetMustSee = false;
    int32_t mUnseenTicks = 0;
    int32_t mReselectTicks = 0;
};

#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "Core/Json/Json.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Actor;

class AvoidMobTypeGoal : public Goal {
public:
    struct Entry {
        CompiledEntityFilter mFilters;
        // for check_if_outnumbered only
        float mMaxDistance = 3.0f;
        float mWalkSpeed = 0.25f;
        float mSprintSpeed = 0.25f;
        float mSprintDistance = 7.0f;
        bool mCheckIfOutnumbered = false;
    };

    struct Options {
        bool mRemoveTarget = false;
        bool mIgnoreVisibility = false;
        // how close a threat makes it run, and how close one keeps it from anything else once it did
        float mMaxDistance = 3.0f;
        float mMaxFlee = 10.0f;
        // how far the spot it runs to may be
        int32_t mHorizontalRange = 16;
        int32_t mVerticalRange = 7;
        std::shared_ptr<json::Value> mOnEscape;
        std::string mSound;
        int32_t mMinSoundInterval = 1;
        int32_t mMaxSoundInterval = 1;
    };

    AvoidMobTypeGoal(std::vector<Entry> entries, Options options);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    const Actor *_findThreat(ServerNetworkHandler &owner, MobActor &mob, float reach, const Entry *&entry) const;

    bool _isOutnumbered(ServerNetworkHandler &owner, MobActor &mob, const Entry &entry) const;

    bool _plan(ServerNetworkHandler &owner, MobActor &mob, const Actor &threat, const Entry &entry);

    bool _fleeStraight(const MobActor &mob, const Vector3f &away);

    int32_t _nextSound() const;

    std::vector<Entry> mEntries;
    Options mOptions;
    const Entry *mEntry = nullptr;
    uint64_t mThreatId = 0;
    Vector3f mDestination;
    int32_t mSoundTicks = 0;
};

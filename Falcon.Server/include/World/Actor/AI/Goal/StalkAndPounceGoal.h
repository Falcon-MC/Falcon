#pragma once

#include "World/Actor/AI/Goal/MeleeAttackGoal.h"
#include "World/Actor/Definition/EntityFilter.h"

class StalkAndPounceGoal final : public MeleeAttackGoal {
public:
    struct Settings {
        float mSpeed = 0.0f;
        float mStalkRange = 10.0f;
        float mPounceRange = 5.0f;
        float mStrikeRange = 2.0f;
        float mLeapHeight = 0.9f;
        float mLeapForce = 0.8f;
        int32_t mInterestTicks = 40;
        int32_t mStuckTicks = 40;
        bool mSetPersistent = false;
        CompiledEntityFilter mStuckBlocks;
    };

    explicit StalkAndPounceGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    enum class Phase { Stalking, Interested, Leaping, Stuck, Finished };

    void _setPhase(ServerNetworkHandler &owner, MobActor &mob, Phase phase);
    void _land(ServerNetworkHandler &owner, MobActor &mob, Actor *target);

    Settings mSettings;
    Phase mPhase = Phase::Finished;
    int32_t mPhaseTicks = 0;
    int32_t mUntilRepath = 0;
};

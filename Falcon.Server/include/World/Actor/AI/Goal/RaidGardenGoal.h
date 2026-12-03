#pragma once

#include "World/Actor/AI/Goal/BaseMoveToBlockGoal.h"

#include <string>
#include <vector>

class RaidGardenGoal final : public BaseMoveToBlockGoal {
public:
    struct Timing {
        int32_t mInitialDelay = 0;
        int32_t mEatDelay = 40;
        int32_t mFullDelay = 2000;
        int32_t mMaxToEat = 6;
    };

    RaidGardenGoal(Settings movement, std::vector<std::string> blocks, Timing timing);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override;

private:
    std::vector<std::string> mBlocks;
    Timing mTiming;
    int32_t mCropsEaten = 0;
    int32_t mTicksAtTarget = 0;
    int64_t mNextRaid = 0;
    bool mFinished = false;
};

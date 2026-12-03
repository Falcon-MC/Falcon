#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/AI/Goal/Goal.h"

class RollGoal final : public Goal {
public:
    explicit RollGoal(float probability);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mProbability;
    int32_t mElapsedTicks = 0;
    Vector3f mRollingMotion;
};

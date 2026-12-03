#pragma once

#include "World/Actor/AI/Goal/Goal.h"

class ScaredGoal final : public Goal {
public:
    ScaredGoal(int32_t soundDelay, int32_t soundInterval);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    int32_t mSoundDelay;
    int32_t mSoundInterval;
    int32_t mUntilSound = 0;
};

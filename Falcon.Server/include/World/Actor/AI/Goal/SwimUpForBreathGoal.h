#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Level/Block/LiquidProperties.h"

class SwimUpForBreathGoal : public Goal {
public:
    SwimUpForBreathGoal(float speed, int32_t searchRadius, int32_t searchHeight, LiquidMaterial material);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    void _findSurface(ServerNetworkHandler &owner, MobActor &mob) const;

    float mSpeed;
    int32_t mSearchRadius;
    int32_t mSearchHeight;
    LiquidMaterial mMaterial;
    int32_t mTicksUntilRepath = 0;
};

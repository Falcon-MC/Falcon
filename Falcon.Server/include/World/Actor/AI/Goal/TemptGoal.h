#pragma once

#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>

class TemptGoal : public Goal {
public:
    TemptGoal(float speed, float range, BehaviorItems items, float stopDistance);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    float mSpeed;
    float mRange;
    BehaviorItems mItems;

private:
    float mStopDistanceSquared;
    int32_t mTicksUntilRepath = 0;
};

// minecraft:behavior.float_tempt: drifts to the player, without a path nor a move control
class FloatTemptGoal : public TemptGoal {
public:
    FloatTemptGoal(float speed, float range, BehaviorItems items, float stopDistance, bool vertically);

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mStopDistance;
    bool mVertically;
};

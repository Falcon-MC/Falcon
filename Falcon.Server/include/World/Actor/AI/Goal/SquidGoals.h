#pragma once

#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>

// the goals of a squid only choose its swim direction. None holds a control: they run together and the last to
// write wins, so most write once, when they start
class SquidIdleGoal : public Goal {
public:
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    int32_t mTicks = 0;
};

class SquidFleeGoal : public Goal {
public:
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    int32_t mTicks = 0;
};

class SquidMoveAwayFromGroundGoal : public Goal {
public:
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;
};

// thrown out of the water, it aims back down
class SquidDiveGoal : public Goal {
public:
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;
};

class SquidOutOfWaterGoal : public Goal {
public:
    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;
};

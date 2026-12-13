#pragma once

#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>

// minecraft:behavior.swell: the creeper stands still while its fuse burns. The fuse is minecraft:explode, which
// minecraft:target_nearby_sensor adds and removes; the goal only holds the creeper and tells which way it swells
class SwellGoal : public Goal {
public:
    struct Settings {
        // the gaps between the collision boxes; the documented defaults
        float mStartDistance = 10.0f;
        float mStopDistance = 2.0f;
    };

    explicit SwellGoal(const Settings &settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Settings mSettings;
    // the target when the goal started: it swells at that one until the goal stops
    uint64_t mTargetRuntimeId = 0;
};

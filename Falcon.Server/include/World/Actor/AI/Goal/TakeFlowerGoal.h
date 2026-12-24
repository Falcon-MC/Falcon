#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "Core/Json/Json.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <memory>

// minecraft:behavior.take_flower: looks at a golem that offers a flower, then walks up and takes it
class TakeFlowerGoal : public Goal {
public:
    struct Settings {
        float mSpeed = 0.5f;
        int32_t mMinimumWait = 80;
        int32_t mMaximumWait = 400;
        Vector3f mSearchArea;
        float mMaxHeadPitch = 30.0f;
        float mMaxHeadYaw = 30.0f;
        float mReach = 2.0f;
        CompiledEntityFilter mFilters;
        std::shared_ptr<json::Value> mOnTake;
    };

    explicit TakeFlowerGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    Settings mSettings;
    int64_t mGolemId = 0;
    // how long the golem holds the flower out before the mob walks to it
    int32_t mWait = 0;
    bool mWalking = false;
};

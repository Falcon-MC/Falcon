#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <memory>
#include <string>

class GiveItemsToOwnerGoal final : public Goal {
public:
    GiveItemsToOwnerGoal(float speed, float reach, float force, float verticalMultiplier, std::string sound,
                        std::shared_ptr<json::Value> onThrow);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mSpeed;
    float mReachSquared;
    float mForce;
    float mVerticalMultiplier;
    std::string mSound;
    std::shared_ptr<json::Value> mOnThrow;
    int32_t mTicksUntilUpdate = 0;
};

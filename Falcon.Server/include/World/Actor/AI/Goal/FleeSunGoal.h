#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "Core/Math/Vector3f.h"

#include <optional>

class FleeSunGoal : public Goal {
public:
    explicit FleeSunGoal(float speed, std::optional<int32_t> coverCooldown = std::nullopt);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mSpeed;
    std::optional<int32_t> mCoverCooldown;
    int64_t mNextSearch = 0;
    Vector3f mShelter;
};

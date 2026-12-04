#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <optional>

class RandomSwimGoal : public Goal {
public:
    RandomSwimGoal(float speed, int32_t horizontalRange, int32_t verticalRange, int32_t interval,
                   std::optional<int32_t> breachCooldown = std::nullopt);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _findTarget(ServerNetworkHandler &owner, const MobActor &mob, Vector3f &target) const;

    float mSpeed;
    int32_t mHorizontalRange;
    int32_t mVerticalRange;
    int32_t mInterval;
    std::optional<int32_t> mBreachCooldown;
    int64_t mNextUseTick = 0;
    Vector3f mTarget;
};

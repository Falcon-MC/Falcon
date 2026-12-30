#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "Core/Math/Vector3f.h"

#include <cstdint>

// minecraft:behavior.random_stroll: now and then a walk to a spot nearby, then nothing until the next one
class RandomStrollGoal : public Goal {
public:
    static constexpr int32_t DEFAULT_VERTICAL_RANGE = 7;

    // interval: one tick in so many starts a walk, 0 starts one at once
    RandomStrollGoal(float speed, int32_t horizontalRange, int32_t verticalRange, int32_t interval);

    // kept for the internal plugins: the walk always ends on standable ground, so the last two change nothing
    RandomStrollGoal(float speed, int32_t range, int32_t interval, bool avoidWater, int32_t maxRetries)
            : RandomStrollGoal(speed, range, DEFAULT_VERTICAL_RANGE, interval) {
        (void) avoidWater;
        (void) maxRetries;
    }

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    float mSpeed;
    int32_t mHorizontalRange;
    int32_t mVerticalRange;
    int32_t mInterval;
    Vector3f mTarget;
};

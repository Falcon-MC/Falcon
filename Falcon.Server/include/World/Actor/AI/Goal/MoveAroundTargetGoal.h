#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"

#include <memory>
#include <random>

namespace json {
    class Value;
}

// minecraft:behavior.move_around_target: the breeze walks around its target, or straight to a distance of it
class MoveAroundTargetGoal : public Goal {
public:
    struct Settings {
        CompiledEntityFilter mFilters;
        float mSpeed = 1.0f;
        float mSpreadDegrees = 360.0f;
        float mMinDistance = 4.0f;
        float mMaxDistance = 8.0f;
    };

    explicit MoveAroundTargetGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    // the point on the line from one spot to another that is left with that distance to go
    static Vector3f pointBefore(const Vector3f &from, const Vector3f &to, float distance);

private:
    Settings mSettings;
    std::mt19937 mRandom;
};

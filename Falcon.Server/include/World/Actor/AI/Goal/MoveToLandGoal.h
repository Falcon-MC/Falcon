#pragma once

#include "World/Actor/AI/Goal/BaseMoveToBlockGoal.h"

// minecraft:behavior.move_to_land: a mob in water heads for solid ground under air, one it has a whole path to
class MoveToLandGoal final : public BaseMoveToBlockGoal {
public:
    explicit MoveToLandGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    bool isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) override;

    bool canReach(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) const override;

    void moveToTarget(MobActor &mob) override;

    float pathEndRadiusSquared() const override;
};

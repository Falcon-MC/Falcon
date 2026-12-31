#pragma once

#include "World/Actor/AI/Goal/MeleeAttackGoal.h"

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <optional>

class StompAttackGoal : public MeleeAttackGoal {
public:
    StompAttackGoal(float speed, float maxRange, int32_t coolDown, float stompMultiplier, float noDamageMultiplier,
                    bool trackTarget);

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    void _tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) override;

private:
    float mStompMultiplier;
    float mNoDamageMultiplier;
    bool mTrackTarget;
    std::optional<Vector3f> mLastSeen;
};

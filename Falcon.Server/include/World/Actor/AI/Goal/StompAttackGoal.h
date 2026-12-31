#pragma once

#include "World/Actor/AI/Goal/MeleeAttackGoal.h"

#include <cstdint>

class StompAttackGoal : public MeleeAttackGoal {
public:
    StompAttackGoal(float speed, float maxRange, int32_t coolDown, float stompMultiplier, float noDamageMultiplier);

protected:
    void _tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) override;

private:
    float mStompMultiplier;
    float mNoDamageMultiplier;
};

#pragma once

#include "World/Actor/AI/Goal/MeleeAttackGoal.h"

#include <string>

class EatMobGoal final : public MeleeAttackGoal {
public:
    EatMobGoal(float speed, float maxRange, float reach, float pull, int32_t duration, std::string sound,
               std::string lootTable);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;
    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    void _tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target) override;

private:
    void _reset(ServerNetworkHandler &owner, MobActor &mob);

    float mPull;
    int32_t mDuration;
    std::string mSound;
    std::string mLootTable;
    int32_t mRemaining = 0;
    int64_t mPrey = 0;
};

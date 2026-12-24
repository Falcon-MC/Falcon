#pragma once

#include "World/Actor/AI/Goal/Goal.h"

class FloatGoal : public Goal {
public:
    static constexpr float DEFAULT_CHANCE = 0.8f;

    // chance: of a jump asked on each tick in the liquid
    explicit FloatGoal(uint8_t controlFlags = 0, float chance = DEFAULT_CHANCE);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

    bool keepsAfloat() const override {
        return true;
    }

private:
    float mChance;
};

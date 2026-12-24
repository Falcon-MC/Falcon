#pragma once

#include "World/Actor/AI/Goal/Goal.h"

class FloatGoal : public Goal {
public:
    struct Settings {
        uint8_t mControlFlags = (uint8_t) GoalControlFlag::Jump;
        // of a jump asked on each tick in the liquid
        float mChance = 0.8f;
        bool mSinksWithPassengers = false;
        int32_t mTicksToDismount = 0;
    };

    FloatGoal() : FloatGoal(Settings()) {}

    explicit FloatGoal(const Settings &settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

    // the travel of a steered mount floats it by itself
    void tickSteered(ServerNetworkHandler &owner, MobActor &mob) override;

    bool keepsAfloat() const override {
        return mSettings.mChance > 0.0f;
    }

private:
    Settings mSettings;
    int32_t mSubmergedTicks = 0;
};

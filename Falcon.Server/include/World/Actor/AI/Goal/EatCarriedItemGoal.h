#pragma once

#include "Protocol/Types/ItemStack.h"
#include "World/Actor/AI/Goal/Goal.h"

class EatCarriedItemGoal final : public Goal {
public:
    explicit EatCarriedItemGoal(int32_t delay);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    int32_t mDelay;
    int64_t mEatAt = 0;
    ItemStack mPreviousItem = ItemStack::air();
};

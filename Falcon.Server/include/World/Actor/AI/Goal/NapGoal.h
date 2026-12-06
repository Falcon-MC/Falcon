#pragma once

#include "World/Actor/AI/Goal/Goal.h"
#include "World/Actor/Definition/EntityFilter.h"

class NapGoal final : public Goal {
public:
    struct Settings {
        CompiledEntityFilter mConditions;
        CompiledEntityFilter mWakeExceptions;
        int32_t mMinCooldown = 0;
        int32_t mMaxCooldown = 0;
        float mDetectDistance = 6.0f;
        float mDetectHeight = 6.0f;
    };

    explicit NapGoal(Settings settings);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _canRest(ServerNetworkHandler &owner, MobActor &mob) const;
    bool _isSafe(ServerNetworkHandler &owner, MobActor &mob) const;

    Settings mSettings;
    int64_t mNextCheck = 0;
    int64_t mNextNap = 0;
};

#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <memory>
#include <string>

class Actor;

class DefendTrustedTargetGoal final : public Goal {
public:
    DefendTrustedTargetGoal(float radius, bool mustSee, std::string sound, std::shared_ptr<json::Value> onDefend);

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;
    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;
    void start(ServerNetworkHandler &owner, MobActor &mob) override;
    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

private:
    bool _canDefendAgainst(ServerNetworkHandler &owner, MobActor &mob, const Actor &attacker) const;

    float mRadiusSquared;
    bool mMustSee;
    std::string mSound;
    std::shared_ptr<json::Value> mOnDefend;
    int64_t mLastDefendedTick = -1;
    int64_t mDefendTick = -1;
    uint64_t mAttacker = 0;
};

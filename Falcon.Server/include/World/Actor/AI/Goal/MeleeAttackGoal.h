#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/AI/Goal/Goal.h"

#include <cstdint>
#include <memory>

class Actor;

class MeleeAttackGoal : public Goal {
public:
    // what every melee goal of the game reads from its component
    struct Options {
        float mReachMultiplier = 2.0f;
        // degrees to each side of the look
        float mFieldOfView = 90.0f;
        // the goal ends and drops its target after a hit: a bee stings once
        bool mAttackOnce = false;
        // one chance in that many each tick to drop the target, 0 for never
        int32_t mRandomStopInterval = 0;
        // a burning mob with an empty hand lights what it hits
        bool mSpreadsFire = false;
        std::shared_ptr<json::Value> mOnAttack;
        std::shared_ptr<json::Value> mOnKill;
    };

    MeleeAttackGoal(float speed, float maxRange, int32_t coolDown, float attackRangeSquared);

    void setOptions(Options options) {
        mOptions = std::move(options);
    }

    // from feet to feet, squared: the wider the mob, the further it reaches
    static float reachSquared(ServerNetworkHandler &owner, const MobActor &mob, const Actor &target, float multiplier);

    bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) override;

    bool canUse(ServerNetworkHandler &owner, MobActor &mob) override;

    void start(ServerNetworkHandler &owner, MobActor &mob) override;

    void stop(ServerNetworkHandler &owner, MobActor &mob) override;

    void tick(ServerNetworkHandler &owner, MobActor &mob) override;

protected:
    virtual void _tryAttack(ServerNetworkHandler &owner, MobActor &mob, Actor &target);

    void _attack(ServerNetworkHandler &owner, MobActor &mob, Actor &target);

    void _spreadFire(ServerNetworkHandler &owner, const MobActor &mob, Actor &target) const;

    int32_t mCoolDown;
    float mAttackRangeSquared;
    int32_t mTicksSinceAttack = 0;
    Options mOptions;
    bool mHasHit = false;

private:
    float mSpeed;
    float mMaxRangeSquared;
    int32_t mLastTargetX = 0;
    int32_t mLastTargetY = 0;
    int32_t mLastTargetZ = 0;
    int32_t mTicksUntilRepath = 0;
    bool mHasLastTarget = false;
};

#include "World/Actor/AI/Goal/RandomLookAroundAndSitGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

namespace {
    // degrees a tick: the game lets the head turn there at once
    const float LOOK_RATE = 180.0f;

    std::mt19937 &sitRandom() {
        static std::mt19937 random(std::random_device{}());
        return random;
    }
}

RandomLookAroundAndSitGoal::RandomLookAroundAndSitGoal(Settings settings) : mSettings(settings) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
    mSettings.mMaxAngle = std::max(mSettings.mMaxAngle, mSettings.mMinAngle);
    mSettings.mMinLookCount = std::max(1, mSettings.mMinLookCount);
    mSettings.mMaxLookCount = std::max(mSettings.mMaxLookCount, mSettings.mMinLookCount);
    mSettings.mMinLookTime = std::max(1, mSettings.mMinLookTime);
    mSettings.mMaxLookTime = std::max(mSettings.mMaxLookTime, mSettings.mMinLookTime);
}

bool RandomLookAroundAndSitGoal::_canSit(ServerNetworkHandler &owner, MobActor &mob) const {
    if (mob.isRiding() || mob.hasPassengers() || mob.getTarget(owner) != nullptr || mob.isSitting())
        return false;
    const auto liquid = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
    return !liquid.water && !liquid.lava;
}

bool RandomLookAroundAndSitGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const bool resume = mSettings.mResumeSitting && mob.getFlags().get(ActorFlag::Sitting);
    if (resume) {
        if (_canSit(owner, mob))
            return true;
        mob.setSittingFlag(owner, mob.isSitting());
        return false;
    }
    if (!mob.isOnGround() || mob.getFlags().get(ActorFlag::Leashed) || owner.getCurrentTick() < mNextUseTick
        || std::uniform_real_distribution<float>(0.0f, 1.0f)(sitRandom()) >= mSettings.mProbability)
        return false;
    return _canSit(owner, mob);
}

bool RandomLookAroundAndSitGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return (mLooksRemaining > 0 || mLookTime > 0)
           && (mSettings.mContinueIfLeashed || !mob.getFlags().get(ActorFlag::Leashed)) && _canSit(owner, mob);
}

void RandomLookAroundAndSitGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mFacing = mob.getBodyRotation();
    mLooksRemaining = std::uniform_int_distribution<int32_t>(mSettings.mMinLookCount,
                                                             mSettings.mMaxLookCount)(sitRandom());
    mLookTime = 0;
    mob.getNavigation().stop(mob);
    mob.setSittingFlag(owner, true);
}

void RandomLookAroundAndSitGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mNextUseTick = owner.getCurrentTick() + mSettings.mCooldown;
    mob.getLookControl().clear();
    mob.setSittingFlag(owner, mob.isSitting());
}

void RandomLookAroundAndSitGoal::tick(ServerNetworkHandler &, MobActor &mob) {
    if (mLookTime == 0) {
        --mLooksRemaining;
        mLookTime = std::uniform_int_distribution<int32_t>(mSettings.mMinLookTime,
                                                          mSettings.mMaxLookTime)(sitRandom());
        const float offset = std::uniform_real_distribution<float>(mSettings.mMinAngle,
                                                                   mSettings.mMaxAngle)(sitRandom());
        const float angle = (mFacing + offset) * (std::numbers::pi_v<float> / 180.0f);
        mOffsetX = -std::sin(angle);
        mOffsetZ = std::cos(angle);
    }
    --mLookTime;
    const Vector3f head = LookControl::headOf(mob);
    mob.getLookControl().setLookAt(Vector3f(head.x + mOffsetX, head.y, head.z + mOffsetZ), LOOK_RATE, LOOK_RATE);
}

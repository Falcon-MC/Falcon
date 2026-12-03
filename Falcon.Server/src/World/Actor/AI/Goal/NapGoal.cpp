#include "World/Actor/AI/Goal/NapGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
    constexpr int32_t CHECK_INTERVAL = 5;
}

NapGoal::NapGoal(Settings settings) : mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look
                            | (uint8_t) GoalControlFlag::Jump);
}

bool NapGoal::_canRest(ServerNetworkHandler &owner, MobActor &mob) const {
    return !mob.isRiding() && mob.getTarget(owner) == nullptr
           && (mSettings.mConditions == nullptr || EntityFilter::test(*mSettings.mConditions, owner, mob));
}

bool NapGoal::_isSafe(ServerNetworkHandler &owner, MobActor &mob) const {
    const Vector3f &position = mob.getPosition();
    const float horizontalSquared = mSettings.mDetectDistance * mSettings.mDetectDistance;
    const float range = std::sqrt(horizontalSquared + mSettings.mDetectHeight * mSettings.mDetectHeight);
    bool safe = true;
    const auto consider = [&](Actor &candidate) {
        if (!safe || &candidate == &mob || !candidate.isAlive() || !candidate.sharesLevelWith(mob))
            return;
        const Vector3f &other = candidate.getPosition();
        const float dx = other.x - position.x;
        const float dz = other.z - position.z;
        if (dx * dx + dz * dz > horizontalSquared || std::fabs(other.y - position.y) > mSettings.mDetectHeight)
            return;
        safe = mSettings.mWakeExceptions != nullptr && EntityFilter::test(*mSettings.mWakeExceptions, owner, mob,
                                                                         &candidate);
    };
    owner.forEachPlayerNear(position, range, [&](ServerPlayer &player) {
        if (player.isSpawned() && !player.isSpectator())
            consider(player);
    });
    owner.forEachActorNear(position, range, [&](ServerActor &actor) {
        if (dynamic_cast<MobActor *>(&actor) != nullptr)
            consider(actor);
    });
    return safe;
}

bool NapGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const int64_t now = owner.getCurrentTick();
    if (now < mNextNap || now < mNextCheck || !_canRest(owner, mob))
        return false;
    mNextCheck = now + CHECK_INTERVAL;
    return _isSafe(owner, mob);
}

bool NapGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (!_canRest(owner, mob))
        return false;
    const int64_t now = owner.getCurrentTick();
    if (now < mNextCheck)
        return true;
    mNextCheck = now + CHECK_INTERVAL;
    return _isSafe(owner, mob);
}

void NapGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
    mob.setSleepingFlag(owner, true);
}

void NapGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    const int32_t minimum = std::max(0, mSettings.mMinCooldown);
    const int32_t maximum = std::max(minimum, mSettings.mMaxCooldown);
    mNextNap = owner.getCurrentTick() + MobActor::randomRange(minimum, maximum);
    mob.setSleepingFlag(owner, false);
}

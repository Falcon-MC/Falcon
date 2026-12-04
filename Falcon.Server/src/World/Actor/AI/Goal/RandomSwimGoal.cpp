#include "World/Actor/AI/Goal/RandomSwimGoal.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    const int32_t TARGET_ATTEMPTS = 10;

    std::mt19937 &swimRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    int32_t randomOffset(int32_t range) {
        return range <= 0 ? 0 : std::uniform_int_distribution<int32_t>(-range, range)(swimRandom());
    }
}

RandomSwimGoal::RandomSwimGoal(float speed, int32_t horizontalRange, int32_t verticalRange, int32_t interval,
                               std::optional<int32_t> breachCooldown)
        : mSpeed(speed), mHorizontalRange(std::max(1, horizontalRange)), mVerticalRange(std::max(0, verticalRange)),
          mInterval(std::max(1, interval)), mBreachCooldown(breachCooldown) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool RandomSwimGoal::_findTarget(ServerNetworkHandler &owner, const MobActor &mob, Vector3f &target) const {
    Level &level = owner.getLevelFor(mob);
    const Vector3f position = mob.getPosition();
    for (int32_t attempt = 0; attempt < TARGET_ATTEMPTS; ++attempt) {
        const Vector3f candidate(std::floor(position.x) + (float) randomOffset(mHorizontalRange) + 0.5f,
                                 std::floor(position.y) + (float) randomOffset(mVerticalRange),
                                 std::floor(position.z) + (float) randomOffset(mHorizontalRange) + 0.5f);
        if (!LiquidBlocksFetch::at(level, candidate).water)
            continue;
        target = candidate;
        if (mBreachCooldown.has_value()) {
            const int32_t x = (int32_t) std::floor(candidate.x);
            const int32_t z = (int32_t) std::floor(candidate.z);
            int32_t y = (int32_t) candidate.y + 1;
            while (y < level.getMaxY() && level.getLiquidInfo(x, y, z).water)
                ++y;
            const BlockState *surface = level.peekBlockPtr(x, y, z);
            const auto liquid = level.getLiquidInfo(x, y, z);
            if (surface == nullptr || surface->mName != BlockNames::AIR || liquid.water || liquid.lava)
                continue;
            target.y = (float) y;
        }
        return true;
    }
    return false;
}

bool RandomSwimGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mBreachCooldown.has_value()
        && (owner.getCurrentTick() < mNextUseTick || !mob.getNavigation().getOptions().mCanBreach))
        return false;
    if (!LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition()).water)
        return false;
    if (std::uniform_int_distribution<int32_t>(0, mInterval - 1)(swimRandom()) != 0)
        return false;

    return _findTarget(owner, mob, mTarget);
}

bool RandomSwimGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return !mob.getNavigation().isDone();
}

void RandomSwimGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().moveTo(mTarget, mSpeed);
}

void RandomSwimGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mob.getNavigation().stop(mob);
    if (mBreachCooldown.has_value())
        mNextUseTick = owner.getCurrentTick() + *mBreachCooldown;
}

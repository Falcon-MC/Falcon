#include "World/Actor/AI/Goal/RandomStrollGoal.h"

#include "World/Actor/AI/Goal/RandomGroundPosition.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <random>

namespace {
    std::mt19937 &strollRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

RandomStrollGoal::RandomStrollGoal(float speed, int32_t horizontalRange, int32_t verticalRange, int32_t interval)
        : mSpeed(speed), mHorizontalRange(std::max(1, horizontalRange)), mVerticalRange(std::max(1, verticalRange)),
          mInterval(std::max(0, interval)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool RandomStrollGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mInterval > 0 && std::uniform_int_distribution<int32_t>(0, mInterval - 1)(strollRandom()) != 0)
        return false;
    if (mob.getTarget(owner) != nullptr)
        return false;

    Vector3i spot;
    if (!RandomGroundPosition::find(owner.getLevelFor(mob), mob, mHorizontalRange, mVerticalRange, nullptr,
                                    strollRandom(), spot))
        return false;
    mTarget = Vector3f((float) spot.x + 0.5f, (float) spot.y, (float) spot.z + 0.5f);
    return true;
}

bool RandomStrollGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    return !mob.getNavigation().isDone();
}

void RandomStrollGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().moveTo(mTarget, mSpeed);
}

void RandomStrollGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.getNavigation().stop(mob);
}

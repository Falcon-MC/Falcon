#include "World/Actor/AI/Goal/SwimWithEntityGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

namespace {
    bool roll(float chance) {
        static std::mt19937 random(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < chance;
    }

    float squared(float value) {
        return value * value;
    }

    bool swimming(Level &level, const Actor &actor) {
        return !actor.isRiding() && LiquidBlocksFetch::at(level, actor.getPosition()).water;
    }
}

SwimWithEntityGoal::SwimWithEntityGoal(Settings settings) : mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool SwimWithEntityGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    Level &level = owner.getLevelFor(mob);
    if (mSettings.mSearchRange <= 0.0f || !swimming(level, mob) || !roll(mSettings.mSuccessRate))
        return false;

    const Actor *nearest = nullptr;
    float closest = squared(mSettings.mSearchRange);
    const auto consider = [&](Actor &candidate) {
        if (&candidate == &mob || !candidate.isAlive() || !candidate.sharesLevelWith(mob))
            return;
        const float distance = mob.distanceSquaredTo(candidate);
        if (distance > closest || !swimming(level, candidate))
            return;
        if (!mSettings.mEntries.empty()
            && std::none_of(mSettings.mEntries.begin(), mSettings.mEntries.end(), [&](const auto &entry) {
                   return (entry.mMaxDistance <= 0.0f || distance <= squared(entry.mMaxDistance))
                          && (entry.mMustSee != 1 || mob.canSee(owner, candidate))
                          && (entry.mFilters == nullptr || EntityFilter::test(*entry.mFilters, owner, mob, &candidate));
               }))
            return;
        closest = distance;
        nearest = &candidate;
    };
    owner.forEachPlayerNear(mob.getPosition(), mSettings.mSearchRange, [&](ServerPlayer &player) {
        if (player.isSpawned() && !player.isSpectator())
            consider(player);
    });
    owner.forEachActorNear(mob.getPosition(), mSettings.mSearchRange, [&](ServerActor &actor) {
        const auto entity = std::as_const(actor).getLevelEntity();
        if (entity ? entity.all_of<MobFlagComponent>() : actor.hasTypeFlag(ActorTypeFlag::MobFlagComponent))
            consider(actor);
    });
    mCompanion = nearest != nullptr && closest > squared(mSettings.mStopDistance) ? nearest->getUniqueId() : 0;
    return mCompanion != 0;
}

bool SwimWithEntityGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *companion = RideSystem::resolve(owner, mCompanion);
    return companion != nullptr && companion->isAlive() && companion->sharesLevelWith(mob)
           && mob.distanceSquaredTo(*companion) <= squared(mSettings.mSearchRange)
           && swimming(owner.getLevelFor(mob), mob);
}

void SwimWithEntityGoal::start(ServerNetworkHandler &, MobActor &) {
    mUntilCheck = 0;
    mMatchingDirection = false;
}

void SwimWithEntityGoal::stop(ServerNetworkHandler &, MobActor &mob) {
    mCompanion = 0;
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}

void SwimWithEntityGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mUntilCheck > 0)
        return;
    mUntilCheck = mSettings.mCheckInterval;

    const Actor *companion = RideSystem::resolve(owner, mCompanion);
    if (companion == nullptr)
        return;
    Level &level = owner.getLevelFor(mob);
    if (!swimming(level, *companion)) {
        mob.getNavigation().stop(mob);
        if (roll(mSettings.mChanceToStop))
            mCompanion = 0;
        return;
    }

    const float distance = mob.distanceSquaredTo(*companion);
    const float directionDistance =
            mMatchingDirection ? mSettings.mCatchUpDistance : mSettings.mMatchDirectionDistance;
    mMatchingDirection = distance <= squared(directionDistance);

    Vector3f destination = companion->getPosition();
    const Vector3f &motion = companion->getMotion();
    const float speed = std::sqrt(squared(motion.x) + squared(motion.y) + squared(motion.z));
    if (speed >= 0.0001f) {
        const float ahead = (mMatchingDirection ? 6.0f : 2.0f) / speed;
        const Vector3f projected(destination.x + motion.x * ahead, destination.y + motion.y * ahead,
                                 destination.z + motion.z * ahead);
        if (LiquidBlocksFetch::at(level, projected).water)
            destination = projected;
    } else if (distance <= squared(mSettings.mStopDistance)) {
        mob.getNavigation().stop(mob);
        return;
    }
    const float multiplier = mMatchingDirection ? mSettings.mCatchUpMultiplier : mSettings.mSpeedMultiplier;
    mob.getNavigation().moveTo(destination, mob.getMovementSpeed() * multiplier);
    mob.getLookControl().setLookAt(destination);
}

#include "World/Actor/AI/Goal/TakeFlowerGoal.h"

#include "Core/Math/AxisAlignedBB.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Component/OfferFlowerTickComponent.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <random>
#include <utility>

namespace {
    const int32_t REPATH_INTERVAL = 10;

    std::mt19937 &flowerRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    const OfferFlowerTickComponent *offerOf(const ServerActor &actor) {
        const auto entity = actor.getLevelEntity();
        return entity ? entity.try_get<const OfferFlowerTickComponent>() : nullptr;
    }
}

TakeFlowerGoal::TakeFlowerGoal(Settings settings) : mSettings(std::move(settings)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool TakeFlowerGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mSettings.mFilters != nullptr && !EntityFilter::test(*mSettings.mFilters, owner, mob))
        return false;

    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(mob).expand(
            mSettings.mSearchArea.x, mSettings.mSearchArea.y, mSettings.mSearchArea.z);
    const float reach = std::max(area.mMaxX - area.mMinX, std::max(area.mMaxY - area.mMinY, area.mMaxZ - area.mMinZ));
    int64_t found = 0;
    owner.forEachActorNear(mob.getPosition(), reach, [&](ServerActor &actor) {
        if (found == 0 && &actor != &mob && actor.isAlive() && actor.sharesLevelWith(mob) && offerOf(actor) != nullptr
            && ActorPushSystem::boundingBoxOf(actor).intersectsWith(area))
            found = actor.getUniqueId();
    });
    mGolemId = found;
    return found != 0;
}

bool TakeFlowerGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    (void) mob;
    const ServerActor *golem = owner.getActor(mGolemId);
    return golem != nullptr && offerOf(*golem) != nullptr;
}

void TakeFlowerGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mWait = mSettings.mMaximumWait > mSettings.mMinimumWait
                    ? std::uniform_int_distribution<int32_t>(mSettings.mMinimumWait,
                                                             mSettings.mMaximumWait - 1)(flowerRandom())
                    : mSettings.mMinimumWait;
    mWalking = false;
    mob.getNavigation().stop(mob);
}

void TakeFlowerGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mGolemId = 0;
    mob.getNavigation().stop(mob);
}

void TakeFlowerGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    ServerActor *golem = owner.getActor(mGolemId);
    const OfferFlowerTickComponent *offer = golem == nullptr ? nullptr : offerOf(*golem);
    if (offer == nullptr)
        return;

    mob.getLookControl().setLookAt(*golem, mSettings.mMaxHeadYaw, mSettings.mMaxHeadPitch);
    // a mob that came late walks at once
    mWalking = mWalking || offer->mTicks >= mWait;
    if (!mWalking)
        return;

    if (offer->mTicks % REPATH_INTERVAL == 0)
        mob.getNavigation().moveTo(golem->getPosition(), mSettings.mSpeed);
    if (mob.distanceSquaredTo(*golem) >= mSettings.mReach * mSettings.mReach)
        return;

    // its golem puts the arm down once the offer is gone
    golem->getLevelEntity().remove<OfferFlowerTickComponent>();
    mob.getNavigation().stop(mob);
    EntityEvents::fireTrigger(owner, mob, mSettings.mOnTake.get(), golem);
}

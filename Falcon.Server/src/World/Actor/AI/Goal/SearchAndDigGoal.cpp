#include "World/Actor/AI/Goal/SearchAndDigGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    void setDigging(ServerNetworkHandler &owner, MobActor &mob, bool digging) {
        if (mob.getFlags().get(ActorFlag::Digging) == digging)
            return;
        mob.getFlags().set(ActorFlag::Digging, digging);
        owner.syncActorFlags(mob);
    }
}

SearchAndDigGoal::SearchAndDigGoal(Settings move, DigSettings dig, const json::Value &component)
        : BaseMoveToBlockGoal(move), mDig(std::move(dig)), mComponent(&component) {}

bool SearchAndDigGoal::isValidTarget(ServerNetworkHandler &owner, MobActor &mob, const Vector3i &position) {
    Level &level = owner.getLevelFor(mob);
    const auto *floor = level.peekBlockPtr(position.x, position.y, position.z);
    const auto *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    return floor != nullptr && above != nullptr && above->mName == BlockNames::AIR
           && std::find(mDig.mBlocks.begin(), mDig.mBlocks.end(), floor->mName) != mDig.mBlocks.end();
}

bool SearchAndDigGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    return !mFinished && BaseMoveToBlockGoal::canContinueToUse(owner, mob);
}

void SearchAndDigGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mDigging = false;
    mFinished = false;
    mElapsedTicks = 0;
    BaseMoveToBlockGoal::start(owner, mob);
    EntityEvents::fireTrigger(owner, mob, mDig.mSearchStarted.get());
}

void SearchAndDigGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    BaseMoveToBlockGoal::stop(owner, mob);
    if (mDigging)
        setDigging(owner, mob, false);
    if (!mFinished)
        EntityEvents::fireTrigger(owner, mob, mDigging ? mDig.mDigFailed.get() : mDig.mSearchFailed.get());
}

void SearchAndDigGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (!mDigging) {
        BaseMoveToBlockGoal::tick(owner, mob);
        if (!isReached())
            return;

        static std::mt19937 random(std::random_device{}());
        mDigTicks = std::uniform_int_distribution<int32_t>(mDig.mMinDigTicks, mDig.mMaxDigTicks)(random);
        mDigging = true;
        mob.getNavigation().stop(mob);
        setDigging(owner, mob, true);
        EntityEvents::fireTrigger(owner, mob, mDig.mDigStarted.get());
    }

    ++mElapsedTicks;
    if (mElapsedTicks == std::clamp(mDig.mDropTick, 1, mDigTicks)) {
        const auto &position = mob.getPosition();
        const float yaw = mob.getRotation().y * 0.01745329252f;
        const Vector3f drop(position.x - std::sin(yaw) * mDig.mDropOffset, position.y + 0.1f,
                            position.z + std::cos(yaw) * mDig.mDropOffset);
        bool found = false;
        for (const ItemStack &item: mob.rollLoot(owner, mDig.mLootTable))
            found |= owner.dropItem(owner.getLevelFor(mob), drop, item, Vector3f(), 10) != nullptr;
        if (found)
            EntityEvents::fireTrigger(owner, mob, mDig.mFound.get());
    }

    if (mElapsedTicks >= mDigTicks) {
        mFinished = true;
        setDigging(owner, mob, false);
        EntityEvents::fireTrigger(owner, mob, mDig.mSucceeded.get());
    }
}

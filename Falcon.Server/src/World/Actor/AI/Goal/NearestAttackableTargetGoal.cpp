#include "World/Actor/AI/Goal/NearestAttackableTargetGoal.h"

#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <utility>

namespace {
    // the head that hides a player from each kind, by the game's exact actor types
    const char *disguiseHeadFor(const std::string &identifier) {
        if (identifier == "minecraft:zombie")
            return "minecraft:zombie_head";
        if (identifier == "minecraft:skeleton")
            return "minecraft:skeleton_skull";
        if (identifier == "minecraft:creeper")
            return "minecraft:creeper_head";
        if (identifier == "minecraft:piglin")
            return "minecraft:piglin_head";
        return nullptr;
    }

    // a player wearing the mob's own head is seen from half as far; the target goal leaves the wither skeleton's
    // skull out
    float disguiseFactorSquared(const MobActor &mob, const Actor &candidate) {
        const auto *player = dynamic_cast<const ServerPlayer *>(&candidate);
        if (player == nullptr)
            return 1.0f;
        const char *head = disguiseHeadFor(mob.getIdentifier());
        if (head == nullptr)
            return 1.0f;
        const ItemStack &helmet = player->getInventory().getArmor(PlayerInventory::ARMOR_HEAD);
        if (helmet.isAir() || helmet.mDefinition == nullptr || std::string(helmet.mDefinition->getIdentifier()) != head)
            return 1.0f;
        return 0.25f;
    }

    std::mt19937 &targetScanRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

NearestAttackableTargetGoal::NearestAttackableTargetGoal(float range, std::vector<Entry> entries, int32_t scanInterval,
                                                         Sight sight)
        : Goal(Category::Target), mRangeSquared(range * range), mScanInterval(scanInterval),
          mMaxRangeSquared(range * range), mEntries(std::move(entries)), mSight(sight) {
    mUsesSight = mSight.mMustSee;
    for (const Entry &entry: mEntries)
        mUsesSight = mUsesSight || entry.mMustSee > 0;

    if (!mEntries.empty()) {
        mMaxRangeSquared = 0.0f;
        for (const Entry &entry: mEntries) {
            const float limit = entry.mMaxDistance > 0.0f ? entry.mMaxDistance * entry.mMaxDistance : mRangeSquared;
            mMaxRangeSquared = std::max(mMaxRangeSquared, limit);
        }
    }
    setRequiredControlFlags((uint8_t) GoalControlFlag::Target);
}

bool NearestAttackableTargetGoal::_scanDue() {
    return mScanInterval <= 0 || std::uniform_int_distribution<int32_t>(0, mScanInterval - 1)(targetScanRandom()) == 0;
}

bool NearestAttackableTargetGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (!_scanDue())
        return false;

    const Actor *nearest = _findNearest(owner, mob);
    mFoundTargetRuntimeId = nearest == nullptr ? 0 : nearest->getRuntimeId();
    return nearest != nullptr;
}

bool NearestAttackableTargetGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    if (target == nullptr || mob.distanceSquaredTo(*target) > mRangeSquared)
        return false;

    if (target->getRuntimeId() != mSightTargetId)
        _resolveSight(owner, mob, *target);

    if (mTargetMustSee) {
        if (mob.canSee(owner, *target))
            mUnseenTicks = 0;
        else if (++mUnseenTicks > mSight.mForgetTicks)
            return false;
    }

    // TODO: the game's reselect cadence is unverified, rescanned at the scan interval for now
    if (mSight.mReselect && ++mReselectTicks >= std::max(1, mScanInterval)) {
        mReselectTicks = 0;
        const Actor *nearest = _findNearest(owner, mob);
        if (nearest != nullptr && nearest != target && mob.setTarget(owner, nearest->getRuntimeId()))
            _resolveSight(owner, mob, *nearest);
    }
    return true;
}

void NearestAttackableTargetGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    if (mFoundTargetRuntimeId != 0)
        mob.setTarget(owner, mFoundTargetRuntimeId);
    mFoundTargetRuntimeId = 0;
    mReselectTicks = 0;
    mSightTargetId = 0;
    if (const Actor *target = mob.getTarget(owner))
        _resolveSight(owner, mob, *target);
}

void NearestAttackableTargetGoal::_resolveSight(ServerNetworkHandler &owner, MobActor &mob, const Actor &target) {
    mSightTargetId = target.getRuntimeId();
    mUnseenTicks = 0;
    mTargetMustSee = mUsesSight && _mustSee(owner, mob, target);
}

void NearestAttackableTargetGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mob.clearTarget();
}

bool NearestAttackableTargetGoal::_matches(ServerNetworkHandler &owner, MobActor &mob, const Actor &candidate) const {
    const float distance = mob.distanceSquaredTo(candidate);
    if (distance > mMaxRangeSquared || !mob.canTarget(candidate))
        return false;

    const float disguise = disguiseFactorSquared(mob, candidate);
    if (mEntries.empty())
        return candidate.isPlayer() && distance <= mRangeSquared * disguise
               && (!mSight.mMustSee || mob.canSee(owner, candidate));

    for (const Entry &entry: mEntries) {
        const float limit = entry.mMaxDistance > 0.0f ? entry.mMaxDistance * entry.mMaxDistance : mRangeSquared;
        if (distance > limit * disguise)
            continue;
        if (entry.mFilters != nullptr && !EntityFilter::test(*entry.mFilters, owner, mob, &candidate))
            continue;
        const bool mustSee = entry.mMustSee < 0 ? mSight.mMustSee : entry.mMustSee != 0;
        if (!mustSee || mob.canSee(owner, candidate))
            return true;
    }
    return false;
}

bool NearestAttackableTargetGoal::_mustSee(ServerNetworkHandler &owner, MobActor &mob, const Actor &target) const {
    if (mEntries.empty())
        return mSight.mMustSee;

    // any entry the target matches without a sight rule frees it, as on acquisition
    const float distance = mob.distanceSquaredTo(target);
    bool matched = false;
    for (const Entry &entry: mEntries) {
        const float limit = entry.mMaxDistance > 0.0f ? entry.mMaxDistance * entry.mMaxDistance : mRangeSquared;
        if (distance > limit)
            continue;
        if (entry.mFilters != nullptr && !EntityFilter::test(*entry.mFilters, owner, mob, &target))
            continue;
        if (!(entry.mMustSee < 0 ? mSight.mMustSee : entry.mMustSee != 0))
            return false;
        matched = true;
    }
    return matched || mSight.mMustSee;
}

Actor *NearestAttackableTargetGoal::_findNearest(ServerNetworkHandler &owner, MobActor &mob) const {
    Actor *nearest = nullptr;
    float nearestDistance = 0.0f;

    const auto consider = [&](Actor &candidate) {
        if (!_matches(owner, mob, candidate))
            return;

        const float distance = mob.distanceSquaredTo(candidate);
        if (nearest == nullptr || distance < nearestDistance) {
            nearest = &candidate;
            nearestDistance = distance;
        }
    };

    owner.forEachPlayerNear(mob.getPosition(), std::sqrt(mMaxRangeSquared), consider);
    if (!mEntries.empty())
        owner.forEachActorNear(mob.getPosition(), std::sqrt(mMaxRangeSquared), consider);

    return nearest;
}

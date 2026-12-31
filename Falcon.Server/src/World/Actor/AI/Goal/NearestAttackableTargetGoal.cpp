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

    const float ARMOR_PIECE_COVER = 0.25f;
    const float MIN_ARMOR_COVER = 0.1f;

    // a player wearing the mob's own head is seen from half as far; the target goal leaves the wither skeleton's
    // skull out
    float disguiseFactor(const MobActor &mob, const Actor &candidate) {
        const auto *player = dynamic_cast<const ServerPlayer *>(&candidate);
        if (player == nullptr)
            return 1.0f;
        const char *head = disguiseHeadFor(mob.getIdentifier());
        if (head == nullptr)
            return 1.0f;
        const ItemStack &helmet = player->getInventory().getArmor(PlayerInventory::ARMOR_HEAD);
        if (helmet.isAir() || helmet.mDefinition == nullptr || std::string(helmet.mDefinition->getIdentifier()) != head)
            return 1.0f;
        return 0.5f;
    }

    std::mt19937 &searchRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    // what is left to see of an invisible target
    float armorCover(const Actor &candidate) {
        int pieces = 0;
        if (const auto *player = dynamic_cast<const ServerPlayer *>(&candidate)) {
            for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
                pieces += player->getInventory().getArmor(slot).isAir() ? 0 : 1;
        } else if (const auto *mob = dynamic_cast<const MobActor *>(&candidate)) {
            const MobEquipment &equipment = mob->getEquipment();
            pieces = equipment.getArmorCount() + (equipment.getSlot(MobEquipment::BODY).isAir() ? 0 : 1);
        }
        return std::max(MIN_ARMOR_COVER, (float) pieces * ARMOR_PIECE_COVER);
    }

}

NearestAttackableTargetGoal::NearestAttackableTargetGoal(float range, std::vector<Entry> entries, Search search,
                                                         Sight sight)
        : Goal(Category::Target), mRangeSquared(range * range), mSearch(search),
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

bool NearestAttackableTargetGoal::_scanDue(const ServerNetworkHandler &owner, const MobActor &mob) {
    if (mSearch.mAttackInterval > 0)
        return std::uniform_int_distribution<int32_t>(0, mSearch.mAttackInterval - 1)(searchRandom()) == 0;
    if (mSearch.mScanInterval <= 1)
        return true;
    // the ticks the unique id completes to a whole interval: of mobs spawned together, the last one looks first
    if (mTicksUntilScan < 0) {
        const uint64_t phase = ((uint64_t) owner.getCurrentTick() + (uint64_t) mob.getUniqueId())
                               % (uint64_t) mSearch.mScanInterval;
        mTicksUntilScan = phase == 0 ? 0 : mSearch.mScanInterval - (int32_t) phase;
    }
    if (mTicksUntilScan-- > 0)
        return false;
    mTicksUntilScan = mSearch.mScanInterval - 1;
    return true;
}

bool NearestAttackableTargetGoal::_drawsSearch() const {
    return mSearch.mProbability >= 1.0f
           || std::uniform_real_distribution<float>(0.0f, 1.0f)(searchRandom()) < mSearch.mProbability;
}

bool NearestAttackableTargetGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (!_scanDue(owner, mob) || !_drawsSearch())
        return false;

    const Actor *nearest = _findNearest(owner, mob);
    mFoundTargetRuntimeId = nearest == nullptr ? 0 : nearest->getRuntimeId();
    return nearest != nullptr;
}

bool NearestAttackableTargetGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (_keepsTarget(owner, mob))
        return true;
    mob.clearTarget();
    return false;
}

bool NearestAttackableTargetGoal::_keepsTarget(ServerNetworkHandler &owner, MobActor &mob) {
    const Actor *target = mob.getTarget(owner);
    // found within the goal's radius, held within the follow range
    const float held = mob.getFollowRange();
    if (target == nullptr || mob.distanceSquaredTo(*target) > std::max(mRangeSquared, held * held))
        return false;

    if (target->getRuntimeId() != mSightTargetId)
        _resolveSight(owner, mob, *target);

    if (mTargetMustSee) {
        if (mob.canSee(owner, *target))
            mUnseenTicks = 0;
        else if (++mUnseenTicks > mSight.mForgetTicks)
            return false;
    }

    // the game looks for a nearer one every tick: at the scan interval here, a crowd would search all the time
    if (mSight.mReselect && ++mReselectTicks >= std::max(1, mSearch.mScanInterval)) {
        mReselectTicks = 0;
        const Actor *nearest = _drawsSearch() ? _findNearest(owner, mob) : nullptr;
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
    // the target outlives the goal: a wolf that turns angry loses the goal it found its prey with and still hunts it
    (void) owner;
    (void) mob;
    mTicksUntilScan = -1;
}

float NearestAttackableTargetGoal::_visibilitySquared(const MobActor &mob, const Actor &candidate) const {
    float factor = disguiseFactor(mob, candidate);
    if (candidate.getFlags().get(ActorFlag::Sneaking))
        factor *= mSight.mSneakMultiplier;
    if (candidate.getFlags().get(ActorFlag::Invisible) && !mob.canSeeInvisible())
        factor *= armorCover(candidate) * mSight.mInvisibleMultiplier;
    return factor * factor;
}

bool NearestAttackableTargetGoal::_matches(ServerNetworkHandler &owner, MobActor &mob, const Actor &candidate) const {
    const float distance = mob.distanceSquaredTo(candidate);
    if (distance > mMaxRangeSquared || !mob.canTarget(candidate))
        return false;

    const float visibility = _visibilitySquared(mob, candidate);
    if (mEntries.empty())
        return candidate.isPlayer() && distance <= mRangeSquared * visibility
               && (!mSight.mMustSee || mob.canSee(owner, candidate));

    for (const Entry &entry: mEntries) {
        const float limit = entry.mMaxDistance > 0.0f ? entry.mMaxDistance * entry.mMaxDistance : mRangeSquared;
        if (distance > limit * visibility)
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

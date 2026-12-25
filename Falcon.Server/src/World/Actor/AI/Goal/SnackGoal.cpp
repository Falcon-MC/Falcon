#include "World/Actor/AI/Goal/SnackGoal.h"

#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <random>

namespace {
    // degrees a tick
    const float LOOK_RATE = 30.0f;
    constexpr float SEARCH_DISTANCE_SQUARED = 36.0f;
    constexpr float PICKUP_DISTANCE_SQUARED = 4.0f;
    constexpr int32_t MIN_EATING_TICKS = 101;
    constexpr int32_t CHEW_INTERVAL = 5;
    constexpr int32_t REPATH_INTERVAL = 10;

    bool roll(float chance) {
        static std::mt19937 random(std::random_device{}());
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < chance;
    }
}

SnackGoal::SnackGoal(BehaviorItems items, float speed, int32_t minCooldown, int32_t maxCooldown, float stopChance)
        : mItems(std::move(items)), mSpeed(speed), mMinCooldown(std::max(0, minCooldown)),
          mMaxCooldown(std::max(mMinCooldown, maxCooldown)), mStopChance(stopChance) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool SnackGoal::_canSnack(ServerNetworkHandler &owner, MobActor &mob) const {
    if (mob.isRiding() || mob.getTarget(owner) != nullptr)
        return false;
    const auto contact = LiquidBlocksFetch::at(owner.getLevelFor(mob), mob.getPosition());
    return !contact.water && !contact.lava;
}

ItemActor *SnackGoal::_findItem(ServerNetworkHandler &owner, MobActor &mob) const {
    float closest = SEARCH_DISTANCE_SQUARED;
    ItemActor *found = nullptr;
    for (const auto &item: owner.getItemEntities()) {
        if (item->isRemoved() || !item->canPickup() || !item->sharesLevelWith(mob))
            continue;
        const float distance = mob.distanceSquaredTo(*item);
        if (distance <= closest && mItems.contains(item->getItem())) {
            closest = distance;
            found = item.get();
        }
    }
    return found;
}

ItemActor *SnackGoal::_currentItem(ServerNetworkHandler &owner, MobActor &mob) const {
    if (mItemRuntimeId == 0)
        return nullptr;
    for (const auto &item: owner.getItemEntities()) {
        if (item->getRuntimeId() == mItemRuntimeId && !item->isRemoved() && item->canPickup()
            && item->sharesLevelWith(mob) && mob.distanceSquaredTo(*item) <= SEARCH_DISTANCE_SQUARED
            && mItems.contains(item->getItem()))
            return item.get();
    }
    return nullptr;
}

bool SnackGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const int64_t now = owner.getCurrentTick();
    if (now < mNextUse || !mob.isOnGround() || !_canSnack(owner, mob))
        return false;
    const ItemStack &held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (!held.isAir())
        return mItems.contains(held);
    const ItemActor *target = _findItem(owner, mob);
    mItemRuntimeId = target == nullptr ? 0 : target->getRuntimeId();
    if (target == nullptr)
        mNextUse = now + REPATH_INTERVAL;
    return target != nullptr;
}

bool SnackGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (mFinished || !_canSnack(owner, mob))
        return false;
    const ItemStack &held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    return held.isAir() ? _currentItem(owner, mob) != nullptr : mItems.contains(held);
}

void SnackGoal::start(ServerNetworkHandler &, MobActor &) {
    mFinished = false;
    mEatingTicks = 0;
    mUntilRepath = 0;
}

void SnackGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    // pickup events can move the mob to another world, which moves its equipment: read it at each use
    ItemStack held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (held.isAir()) {
        ItemActor *item = _currentItem(owner, mob);
        if (item == nullptr)
            return;
        mob.getLookControl().setLookAt(*item, LOOK_RATE, LOOK_RATE);
        if (mob.distanceSquaredTo(*item) > PICKUP_DISTANCE_SQUARED) {
            if (mUntilRepath > 0 && mob.getNavigation().isDone()) {
                mFinished = true;
                return;
            }
            if (--mUntilRepath <= 0) {
                mUntilRepath = REPATH_INTERVAL;
                mob.getNavigation().moveTo(*item, mSpeed);
            }
            return;
        }
        held = item->getItem();
        held.mCount = 1;
        if (owner.getScriptEngine().beforeEntityItemPickup(mob, *item, held)) {
            mFinished = true;
            return;
        }
        mob.getEquipment().setSlot(MobEquipment::MAINHAND, held);
        mob.getEquipment().broadcast(owner, mob);
        if (--item->getItem().mCount <= 0)
            ItemActorHandler::collect(owner, *item, mob);
        else
            ItemActorHandler::refresh(owner, *item);
        owner.getScriptEngine().onEntityItemPickup(mob, held);
        mItemRuntimeId = 0;
    }

    mob.getNavigation().stop(mob);
    if (mEatingTicks == 0) {
        mob.getFlags().set(ActorFlag::Sitting, true);
        mob.getFlags().set(ActorFlag::Eating, true);
        owner.syncActorFlags(mob);
    }
    ++mEatingTicks;
    if (mEatingTicks % CHEW_INTERVAL == 0) {
        mob.playDefinitionSound(owner, "eat");
        _syncEatingCounter(owner, mob);
    }
    if (mEatingTicks >= MIN_EATING_TICKS && roll(mStopChance)) {
        mob.getEquipment().setSlot(MobEquipment::MAINHAND, --held.mCount > 0 ? held : ItemStack::air());
        mob.getEquipment().broadcast(owner, mob);
        mFinished = true;
    }
}

void SnackGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mItemRuntimeId = 0;
    mNextUse = owner.getCurrentTick() + MobActor::randomRange(mMinCooldown, mMaxCooldown);
    mob.getNavigation().stop(mob);
    if (mEatingTicks == 0)
        return;
    mob.getFlags().set(ActorFlag::Sitting, mob.isSitting());
    mob.getFlags().set(ActorFlag::Eating, false);
    owner.syncActorFlags(mob);
    mEatingTicks = 0;
    _syncEatingCounter(owner, mob);
}

void SnackGoal::_syncEatingCounter(ServerNetworkHandler &owner, MobActor &mob) const {
    EntityDataMap metadata;
    EntityDataEntry entry;
    entry.mId = ActorFlags::EATING_COUNTER_DATA_ID;
    entry.mFormat = EntityDataFormat::Int;
    entry.mIntValue = mEatingTicks;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(mob, metadata);
}

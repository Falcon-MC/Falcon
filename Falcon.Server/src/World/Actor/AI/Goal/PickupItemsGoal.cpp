#include "World/Actor/AI/Goal/PickupItemsGoal.h"

#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Mob/Component/MobShareables.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Level.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Math/VectorMath.h"
#include "Scripting/ScriptEngine.h"

#include <algorithm>

namespace {
    // degrees a tick
    const float LOOK_RATE = 30.0f;
    const int32_t REPATH_INTERVAL = 10;

    using VectorMath::distanceSquared;

    bool canPickUp(ServerNetworkHandler &owner, const MobActor &mob) {
        return owner.getLevelFor(mob).getGameRules().getBool("mobgriefing");
    }
}

PickupItemsGoal::PickupItemsGoal(float speed, float maxDistance, float goalRadius, int32_t hurtCooldownTicks,
                                 bool stopIfHolding, std::shared_ptr<json::Value> onStart,
                                 std::shared_ptr<json::Value> onEnd, bool matchHeldItem)
        : mSpeed(speed), mMaxDistance(maxDistance), mGoalRadius(goalRadius), mHurtCooldownTicks(hurtCooldownTicks),
          mStopIfHolding(stopIfHolding), mMatchHeldItem(matchHeldItem), mOnStart(std::move(onStart)),
          mOnEnd(std::move(onEnd)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move);
}

bool PickupItemsGoal::_isAvailable(ServerNetworkHandler &owner, const MobActor &mob, const ItemActor &item) const {
    return !item.isRemoved() && item.canPickup() && item.sharesLevelWith(mob)
           && distanceSquared(item.getPosition(), mob.getPosition()) <= mMaxDistance * mMaxDistance
           && (mMatchHeldItem ? _matchingPickupCount(mob, item) > 0 : MobShareables::wants(owner, mob, item.getItem()));
}

ItemActor *PickupItemsGoal::_findItem(ServerNetworkHandler &owner, const MobActor &mob) const {
    ItemActor *nearest = nullptr;
    float nearestDistance = 0.0f;
    for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities()) {
        // whether the mob wants it costs far more than the distance: asked last, of a closer item only
        const float distance = distanceSquared(item->getPosition(), mob.getPosition());
        if ((nearest != nullptr && distance >= nearestDistance) || !_isAvailable(owner, mob, *item))
            continue;

        nearest = item.get();
        nearestDistance = distance;
    }
    return nearest;
}

ItemActor *PickupItemsGoal::_currentItem(ServerNetworkHandler &owner) const {
    for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities()) {
        if (item->getRuntimeId() == mItemRuntimeId)
            return item.get();
    }
    return nullptr;
}

bool PickupItemsGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (owner.getCurrentTick() - mob.getLastHurtTick() < mHurtCooldownTicks)
        return false;
    if (mStopIfHolding && !mob.getEquipment().getSlot(MobEquipment::MAINHAND).isAir())
        return false;
    if (owner.getItemEntities().empty() || !canPickUp(owner, mob))
        return false;

    const ItemActor *item = _findItem(owner, mob);
    if (item == nullptr)
        return false;

    mItemRuntimeId = item->getRuntimeId();
    return true;
}

bool PickupItemsGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const ItemActor *item = _currentItem(owner);
    return item != nullptr && canPickUp(owner, mob) && _isAvailable(owner, mob, *item)
           && owner.getCurrentTick() - mob.getLastHurtTick() >= mHurtCooldownTicks
           && !(mStopIfHolding && !mob.getEquipment().getSlot(MobEquipment::MAINHAND).isAir());
}

void PickupItemsGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    mRepathTicks = 0;
    EntityEvents::fireTrigger(owner, mob, mOnStart.get());
}

void PickupItemsGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    mItemRuntimeId = 0;
    mob.getNavigation().stop(mob);
    EntityEvents::fireTrigger(owner, mob, mOnEnd.get());
}

void PickupItemsGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    ItemActor *item = _currentItem(owner);
    if (item == nullptr)
        return;

    mob.getLookControl().setLookAt(*item, LOOK_RATE, LOOK_RATE);
    if (distanceSquared(item->getPosition(), mob.getPosition()) <= mGoalRadius * mGoalRadius) {
        _pickUp(owner, mob, *item);
        return;
    }

    if (--mRepathTicks > 0)
        return;

    mRepathTicks = REPATH_INTERVAL;
    mob.getNavigation().moveTo(*item, mSpeed);
}

int PickupItemsGoal::_matchingPickupCount(const MobActor &mob, const ItemActor &item) const {
    const ItemStack &stack = item.getItem();
    const MobEquipment &equipment = mob.getEquipment();
    if (!PlayerInventory::canStack(equipment.getSlot(MobEquipment::MAINHAND), stack))
        return 0;

    const int limit = PlayerInventory::getMaxStackSize(stack);
    int room = 0;
    for (int slot = 0; slot < mob.getInventoryCapacity(); ++slot) {
        const ItemStack &stored = equipment.getInventoryItem(slot);
        if (stored.isAir())
            return std::min(limit, stack.mCount);
        if (PlayerInventory::canStack(stored, stack))
            room = std::max(room, limit - stored.mCount);
    }
    return std::min(room, stack.mCount);
}

void PickupItemsGoal::_pickUp(ServerNetworkHandler &owner, MobActor &mob, ItemActor &item) {
    // a start event can change the rule after the goal chose an item
    if (!canPickUp(owner, mob))
        return;
    ItemStack pickedUp = item.getItem();
    pickedUp.mCount = mMatchHeldItem ? _matchingPickupCount(mob, item) : 1;
    if (pickedUp.mCount <= 0 || owner.getScriptEngine().beforeEntityItemPickup(mob, item, pickedUp))
        return;
    const bool stored = mMatchHeldItem ? mob.getEquipment().addInventoryItem(pickedUp, mob.getInventoryCapacity())
                                       : MobShareables::take(owner, mob, pickedUp);
    if (!stored)
        return;
    // it may hold the gear of a dead player: it does not go when nobody is around
    mob.setPersistent(true);
    owner.getScriptEngine().onEntityItemPickup(mob, pickedUp);

    ItemStack &remaining = item.getItem();
    remaining.mCount -= pickedUp.mCount;
    if (remaining.mCount <= 0)
        ItemActorHandler::collect(owner, item, mob);
    else
        ItemActorHandler::refresh(owner, item);
    mItemRuntimeId = 0;
}

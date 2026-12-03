#include "World/Actor/AI/Goal/EatCarriedItemGoal.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemData.h"

#include <random>

namespace {
    const FoodItemComponent *foodOf(const ItemStack &item) {
        if (item.isAir())
            return nullptr;
        const auto *food = ItemDataTable::getComponents(item.mDefinition->getIdentifier()).get<FoodItemComponent>();
        return food != nullptr && food->isEdible() ? food : nullptr;
    }
}

EatCarriedItemGoal::EatCarriedItemGoal(int32_t delay) : mDelay(delay) {
}

bool EatCarriedItemGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    const ItemStack &held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (foodOf(held) == nullptr) {
        mPreviousItem = ItemStack::air();
        return false;
    }
    const int64_t now = owner.getCurrentTick();
    if (!PlayerInventory::canStack(mPreviousItem, held) || mPreviousItem.mCount != held.mCount) {
        mEatAt = now + mDelay;
        mPreviousItem = held;
    }
    return now >= mEatAt && mob.isOnGround() && mob.getTarget(owner) == nullptr;
}

bool EatCarriedItemGoal::canContinueToUse(ServerNetworkHandler &, MobActor &) {
    return false;
}

void EatCarriedItemGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    MobEquipment &equipment = mob.getEquipment();
    ItemStack held = equipment.getSlot(MobEquipment::MAINHAND);
    const FoodItemComponent *food = foodOf(held);
    if (food == nullptr)
        return;

    equipment.setSlot(MobEquipment::MAINHAND, --held.mCount > 0 ? held : ItemStack::air());
    equipment.broadcast(owner, mob);
    mPreviousItem = ItemStack::air();
    mob.playDefinitionSound(owner, "eat");

    static std::mt19937 random(std::random_device{}());
    for (const FoodEffect &effect: food->getEffects()) {
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < effect.mChance)
            owner.addEffect(mob, (MobEffectId) effect.mEffectId, effect.mAmplifier, effect.mDurationTicks);
    }
}

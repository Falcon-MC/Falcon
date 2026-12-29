#include "World/Item/BowItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM_CUSTOM(
        BowItem, 60, [](const std::string &identifier) { return identifier == "minecraft:bow"; },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<BowItem>(item); });

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/RangedWeaponHelpers.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

using namespace RangedWeaponHelpers;

namespace {
    const int32_t BOW_MINIMUM_TICKS = 3;
    const int32_t FLAME_ARROW_FIRE_TICKS = 5 * 20;

    void applyBowEnchantments(const ItemStack &bow, ProjectileData &data) {
        data.mPowerLevel = ItemEnchantments::getLevel(bow, EnchantmentIds::POWER);
        data.mPunchLevel = ItemEnchantments::getLevel(bow, EnchantmentIds::PUNCH);

        if (ItemEnchantments::getLevel(bow, EnchantmentIds::FLAME) > 0)
            data.mFlameTicks = FLAME_ARROW_FIRE_TICKS;

        if (ItemEnchantments::getLevel(bow, EnchantmentIds::INFINITY_ENCHANTMENT) > 0)
            data.mPickupCreativeOnly = true;
    }
}

BowItem::BowItem(const Item &base) : Item(base) {}

int32_t BowItem::getUseDuration(const ItemStack &item) const {
    (void) item;
    return 72000;
}

bool BowItem::onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    (void) owner;
    (void) item;

    if (!hasFiniteResources(player))
        return true;

    return findArrowSlot(player) >= 0;
}

ItemReleaseResult BowItem::onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                       int32_t elapsedTicks) const {
    const bool finiteResources = hasFiniteResources(player);
    const int arrowSlot = findArrowSlot(player);
    if (finiteResources && arrowSlot < 0)
        return ItemReleaseResult::Stopped;

    // the draw scales the player arrow's power
    const float draw = chargeForce(elapsedTicks, 1.0f);
    if (draw < 0.1f || elapsedTicks < BOW_MINIMUM_TICKS)
        return ItemReleaseResult::Stopped;

    ServerActor *arrow = owner.spawnProjectile(player, ARROW_ACTOR, draw, 0.0f, &item);
    if (arrow == nullptr)
        return ItemReleaseResult::Stopped;

    ProjectileData &data = arrow->getProjectileData();
    data.mCritical = draw >= 1.0f;
    arrow->getFlags().set(ActorFlag::Critical, data.mCritical);
    if (arrowSlot >= 0) {
        data.mPickupItem = ammunitionAt(player, arrowSlot);
        data.mPickupItem.mCount = 1;
        data.mPotionId = data.mPickupItem.mDamage - 1;
    }
    applyBowEnchantments(item, data);

    if (data.mPickupCreativeOnly)
        data.mPickupItem = ItemStack::air();

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::BOW, player.getPosition(), "minecraft:player");

    if (finiteResources) {
        if (!data.mPickupCreativeOnly)
            consumeAmmunitionAt(owner, player, arrowSlot);
        owner.damagePlayerHeldItem(player, 1);
    }

    return ItemReleaseResult::Completed;
}

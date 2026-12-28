#include "World/Item/CrossbowItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM_CUSTOM(
        CrossbowItem, 61, [](const std::string &identifier) { return identifier == "minecraft:crossbow"; },
        [](const Item &item) -> std::unique_ptr<Item> { return std::make_unique<CrossbowItem>(item); });

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/RangedWeaponHelpers.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

using namespace RangedWeaponHelpers;

namespace {
    const char *CHARGED_ITEM_TAG = "chargedItem";
    const char *CHARGED_DAMAGE_TAG = "Damage";
    const char *CHARGED_LOAD_TICK_TAG = "LoadTick";
    const int64_t CROSSBOW_FIRE_DELAY_TICKS = 5;

    // multishot turns the side arrows this far off the middle one
    const float MULTISHOT_SPREAD_DEGREES = 10.0f;
    const int32_t CROSSBOW_LOAD_TICKS = 25;
    const int32_t CROSSBOW_QUICK_CHARGE_TICKS = 5;

    bool isCrossbowLoaded(const ItemStack &item) {
        return item.mTag.getType() == Tag::Type::Compound && item.mTag.get(CHARGED_ITEM_TAG) != nullptr;
    }

    int64_t crossbowLoadTick(const ItemStack &item) {
        if (item.mTag.getType() != Tag::Type::Compound)
            return 0;

        const Tag *charged = item.mTag.get(CHARGED_ITEM_TAG);
        if (charged == nullptr || charged->getType() != Tag::Type::Compound)
            return 0;

        return (int64_t) charged->getInt(CHARGED_LOAD_TICK_TAG);
    }

    // the game saves the loaded arrow as a whole stack: without its Count the client reads it empty, unloaded
    void putChargedArrow(ServerNetworkHandler &owner, ItemStack &crossbow, const ItemStack *arrow) {
        ItemStack charged;
        if (arrow != nullptr)
            charged = *arrow;
        else
            charged.mDefinition = owner.getItemDefinitions().getDefinition(ARROW_IDENTIFIER);
        charged.mCount = 1;

        Tag chargedItem = ItemStackNbt::write(charged);
        chargedItem.putInt(CHARGED_LOAD_TICK_TAG, (int32_t) owner.getCurrentTick());
        if (crossbow.mTag.getType() != Tag::Type::Compound)
            crossbow.mTag = Tag::ofCompound();
        crossbow.mTag.put(CHARGED_ITEM_TAG, std::move(chargedItem));
    }
}

CrossbowItem::CrossbowItem(const Item &base) : Item(base) {}

// the game starts the use for the charge time: 25 ticks, 5 fewer per quick charge level
int32_t CrossbowItem::getUseDuration(const ItemStack &item) const {
    return getChargeTicks(item);
}

bool CrossbowItem::canBreakBlocks(const ItemStack &item) const {
    return !isCrossbowLoaded(item);
}

bool CrossbowItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (!isCrossbowLoaded(item))
        return false;

    if (owner.getCurrentTick() - crossbowLoadTick(item) <= CROSSBOW_FIRE_DELAY_TICKS)
        return false;

    const int32_t multishot = ItemEnchantments::getLevel(item, EnchantmentIds::MULTISHOT);
    const int32_t piercing = ItemEnchantments::getLevel(item, EnchantmentIds::PIERCING);
    const int32_t shots = multishot > 0 ? 3 : 1;
    // the game hands the loaded arrow back from the middle shot; a creative shooter's gives nothing
    const Tag *loaded = item.mTag.get(CHARGED_ITEM_TAG);
    const ItemStack pickup = loaded != nullptr && hasFiniteResources(player)
                                     ? ItemStackNbt::read(*loaded, owner.getCodecContext())
                                     : ItemStack::air();

    bool fired = false;
    for (int32_t index = 0; index < shots; ++index) {
        const float spread = index == 0 ? 0.0f : index == 1 ? -MULTISHOT_SPREAD_DEGREES : MULTISHOT_SPREAD_DEGREES;
        ServerActor *arrow = owner.spawnProjectile(player, ARROW_ACTOR, 1.0f, 0.0f, nullptr, spread);
        if (arrow == nullptr)
            continue;

        fired = true;
        ProjectileData &data = arrow->getProjectileData();
        data.mCritical = true;
        arrow->getFlags().set(ActorFlag::Critical, true);
        arrow->setPiercing(piercing);
        const Tag *charged = item.mTag.get(CHARGED_ITEM_TAG);
        if (charged != nullptr) {
            const int32_t damage = charged->getShort(CHARGED_DAMAGE_TAG, 0);
            data.mPotionId = damage > 0 ? damage - 1 : -1;
        }
        if (index == 0)
            data.mPickupItem = pickup;

        if (index > 0)
            data.mPickupCreativeOnly = true;
    }

    if (!fired)
        return false;

    ItemStack updated = item;
    if (updated.mTag.getType() == Tag::Type::Compound)
        updated.mTag.remove(CHARGED_ITEM_TAG);
    player.getInventory().setItemInHand(std::move(updated));
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                          player.getInventory().getSelectedSlot());

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::CROSSBOW_SHOOT, player.getPosition(),
                         "minecraft:player");
    return true;
}

int32_t CrossbowItem::getChargeTicks(const ItemStack &item) {
    const int32_t quickCharge = ItemEnchantments::getLevel(item, EnchantmentIds::QUICK_CHARGE);
    return CROSSBOW_LOAD_TICKS - quickCharge * CROSSBOW_QUICK_CHARGE_TICKS;
}

void CrossbowItem::loadHeld(ServerNetworkHandler &owner, MobActor &mob) {
    ItemStack held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (held.isAir() || isCrossbowLoaded(held))
        return;

    putChargedArrow(owner, held, nullptr);
    mob.getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
    mob.getEquipment().broadcast(owner, mob);
}

void CrossbowItem::unloadHeld(ServerNetworkHandler &owner, MobActor &mob) {
    ItemStack held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (held.isAir() || !isCrossbowLoaded(held))
        return;

    held.mTag.remove(CHARGED_ITEM_TAG);
    mob.getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
    mob.getEquipment().broadcast(owner, mob);
}

bool CrossbowItem::onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (isCrossbowLoaded(item))
        return false;

    if (hasFiniteResources(player) && findArrowSlot(player) < 0)
        return false;

    const bool quickCharge = ItemEnchantments::getLevel(item, EnchantmentIds::QUICK_CHARGE) > 0;
    owner.playLevelSound(owner.getLevelFor(player),
                         quickCharge ? LevelSoundEvent::CROSSBOW_QUICK_CHARGE_START
                                     : LevelSoundEvent::CROSSBOW_LOADING_START,
                         player.getPosition(), "minecraft:player");
    return true;
}

void CrossbowItem::onUsingTick(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                               int32_t elapsedTicks) const {
    if (isCrossbowLoaded(item))
        return;

    if (elapsedTicks < getChargeTicks(item))
        return;

    const bool finiteResources = hasFiniteResources(player);
    const int arrowSlot = findArrowSlot(player);
    if (finiteResources && arrowSlot < 0)
        return;

    const ItemStack used = item;
    const int32_t duration = player.getItemUseDuration();
    ItemStack updated = used;
    putChargedArrow(owner, updated, arrowSlot >= 0 ? &arrowAt(player, arrowSlot) : nullptr);
    player.getInventory().setItemInHand(std::move(updated));
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                          player.getInventory().getSelectedSlot());

    if (finiteResources) {
        consumeArrow(owner, player, arrowSlot);
        owner.damagePlayerHeldItem(player, 2);
    }

    owner.playLevelSound(owner.getLevelFor(player),
                         ItemEnchantments::getLevel(used, EnchantmentIds::QUICK_CHARGE) > 0
                                 ? LevelSoundEvent::CROSSBOW_QUICK_CHARGE_END
                                 : LevelSoundEvent::CROSSBOW_LOADING_END,
                         player.getPosition(), "minecraft:player");

    // the game ends the use once the charge time runs out: kept on, each shot would reload at once
    owner.stopItemUse(player);
    owner.completeItemUse(player, used, duration);
    owner.emitItemUse(player, used);
}

ItemReleaseResult CrossbowItem::onStopUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                            int32_t elapsedTicks) const {
    (void) owner;
    (void) player;
    (void) item;
    (void) elapsedTicks;
    return ItemReleaseResult::Stopped;
}

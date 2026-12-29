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
#include "World/Item/FireworkRocketItem.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/RangedWeaponHelpers.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

using namespace RangedWeaponHelpers;

namespace {
    const char *CHARGED_ITEM_TAG = "chargedItem";
    const char *CHARGED_LOAD_TICK_TAG = "LoadTick";
    const int64_t CROSSBOW_FIRE_DELAY_TICKS = 5;

    // multishot turns the side projectiles this far off the middle one
    const float MULTISHOT_SPREAD_DEGREES = 10.0f;
    const int32_t CROSSBOW_LOAD_TICKS = 25;
    const int32_t CROSSBOW_QUICK_CHARGE_TICKS = 5;

    const Tag *chargedItemOf(const ItemStack &item) {
        const Tag *charged = item.mTag.isCompound() ? item.mTag.get(CHARGED_ITEM_TAG) : nullptr;
        return charged != nullptr && charged->isCompound() && charged->getByte("Count") > 0 ? charged : nullptr;
    }

    bool isFirework(const ItemStack &item) {
        if (item.isAir())
            return false;
        const Item *type = VanillaItems::fromIdentifier(item.mDefinition->getIdentifier());
        return dynamic_cast<const FireworkRocketItem *>(type) != nullptr;
    }

    int findAmmunitionSlot(const ServerPlayer &player) {
        if (isFirework(player.getInventory().getOffhand()))
            return OFFHAND_SLOT;
        return findArrowSlot(player);
    }

    int32_t shotCount(const ItemStack &crossbow) {
        return ItemEnchantments::getLevel(crossbow, EnchantmentIds::MULTISHOT) > 0 ? 3 : 1;
    }

    // multishot stores the number of projectiles in the loaded stack, but consumes one item
    void putChargedAmmunition(ServerNetworkHandler &owner, ItemStack &crossbow, ItemStack ammunition, int32_t shots) {
        ammunition.mCount = shots;
        Tag chargedItem = ItemStackNbt::write(ammunition);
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
    return chargedItemOf(item) == nullptr;
}

bool CrossbowItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    const Tag *loaded = chargedItemOf(item);
    if (loaded == nullptr)
        return false;

    if (loaded->contains(CHARGED_LOAD_TICK_TAG)) {
        // the saved tick can come from before a server restart
        const int64_t sinceLoad = owner.getCurrentTick() - loaded->getInt(CHARGED_LOAD_TICK_TAG);
        if (sinceLoad >= 0 && sinceLoad <= CROSSBOW_FIRE_DELAY_TICKS)
            return false;
    }

    ItemStack ammunition = ItemStackNbt::read(*loaded, owner.getCodecContext());
    const bool firework = isFirework(ammunition);
    if (!firework && (ammunition.isAir() || ammunition.mDefinition->getIdentifier() != ARROW_IDENTIFIER))
        return false;

    // older Falcon saves stored one projectile even with multishot
    const int32_t shots = ammunition.mCount == 3 ? 3 : shotCount(item);
    ammunition.mCount = 1;
    const int32_t piercing = ItemEnchantments::getLevel(item, EnchantmentIds::PIERCING);

    bool fired = false;
    for (int32_t index = 0; index < shots; ++index) {
        const float spread = index == 0 ? 0.0f : index == 1 ? -MULTISHOT_SPREAD_DEGREES : MULTISHOT_SPREAD_DEGREES;
        if (firework) {
            if (FireworkRocketItem::shoot(owner, player, ammunition, spread) != nullptr)
                fired = true;
            continue;
        }

        ServerActor *arrow = owner.spawnProjectile(player, ARROW_ACTOR, 1.0f, 0.0f, nullptr, spread);
        if (arrow == nullptr)
            continue;

        fired = true;
        ProjectileData &data = arrow->getProjectileData();
        data.mCritical = true;
        arrow->getFlags().set(ActorFlag::Critical, true);
        arrow->setPiercing(piercing);
        data.mPotionId = ammunition.mDamage > 0 ? ammunition.mDamage - 1 : -1;
        if (index == 0 && hasFiniteResources(player))
            data.mPickupItem = ammunition;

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
    if (hasFiniteResources(player))
        owner.damagePlayerHeldItem(player, firework ? 3 : shots);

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
    if (held.isAir() || chargedItemOf(held) != nullptr)
        return;

    putChargedAmmunition(owner, held, owner.createItemStack(ARROW_IDENTIFIER, 1), 1);
    mob.getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
    mob.getEquipment().broadcast(owner, mob);
}

void CrossbowItem::unloadHeld(ServerNetworkHandler &owner, MobActor &mob) {
    ItemStack held = mob.getEquipment().getSlot(MobEquipment::MAINHAND);
    if (held.isAir() || chargedItemOf(held) == nullptr)
        return;

    held.mTag.remove(CHARGED_ITEM_TAG);
    mob.getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
    mob.getEquipment().broadcast(owner, mob);
}

bool CrossbowItem::onStartUsing(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (chargedItemOf(item) != nullptr)
        return false;

    if (hasFiniteResources(player) && findAmmunitionSlot(player) < 0)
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
    if (chargedItemOf(item) != nullptr)
        return;

    if (elapsedTicks < getChargeTicks(item))
        return;

    const bool finiteResources = hasFiniteResources(player);
    const int ammunitionSlot = findAmmunitionSlot(player);
    if (finiteResources && ammunitionSlot < 0) {
        owner.stopItemUse(player);
        return;
    }

    const ItemStack used = item;
    const int32_t duration = player.getItemUseDuration();
    ItemStack updated = used;
    putChargedAmmunition(owner, updated,
                         ammunitionSlot >= 0 ? ammunitionAt(player, ammunitionSlot)
                                             : owner.createItemStack(ARROW_IDENTIFIER, 1),
                         shotCount(used));
    player.getInventory().setItemInHand(std::move(updated));
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                          player.getInventory().getSelectedSlot());

    if (finiteResources)
        consumeAmmunitionAt(owner, player, ammunitionSlot);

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

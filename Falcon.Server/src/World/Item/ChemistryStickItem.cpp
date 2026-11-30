#include "World/Item/ChemistryStickItem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

FALCON_REGISTER_ITEM(ChemistryStickItem, 100);

namespace {
    const char *const GLOW_STICK = "minecraft:glow_stick";
    const char *const SPARKLER = "minecraft:sparkler";
    const char *const TAG_DAMAGE = "Damage";

    const ChemistryStickItem *stickOf(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return nullptr;
        const Item *type = VanillaItems::fromIdentifier(item.mDefinition->getIdentifier());
        return dynamic_cast<const ChemistryStickItem *>(type);
    }
}

bool ChemistryStickItem::matches(const std::string &identifier) {
    return identifier == GLOW_STICK || identifier == SPARKLER;
}

bool ChemistryStickItem::isSparkler() const {
    return getIdentifier() == SPARKLER;
}

bool ChemistryStickItem::isLit(const ItemStack &item) {
    return item.mDamage >= LIT;
}

bool ChemistryStickItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    if (isLit(item))
        return false;

    PlayerInventory &inventory = player.getInventory();
    ItemStack lit = inventory.getItemInHand();
    lit.mDamage += LIT;
    inventory.setItem(inventory.getSelectedSlot(), std::move(lit));
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    owner.playLevelSound(owner.getLevelFor(player), isSparkler() ? "sparkler.use" : "glowstick.use",
                         player.getPosition());
    return true;
}

bool ChemistryStickItem::_burn(ItemStack &item, int32_t maxDurability) {
    if (!item.mTag.isCompound())
        item.mTag = Tag::ofCompound();
    const int32_t burnt = item.mTag.getInt(TAG_DAMAGE, 0) + 1;
    if (burnt >= maxDurability) {
        item = ItemStack::air();
        return false;
    }
    item.mTag.putInt(TAG_DAMAGE, burnt);
    return true;
}

void ChemistryStickItem::tickPlayer(ServerNetworkHandler &owner, ServerPlayer &player) {
    const bool burns = owner.getCurrentTick() % BURN_INTERVAL_TICKS == 0;
    Level &level = owner.getLevelFor(player);
    const bool inWater = LiquidBlocksFetch::at(level, player.getPosition()).water;
    PlayerInventory &inventory = player.getInventory();

    const auto tick = [&](ItemStack item, bool &changed) {
        const ChemistryStickItem *stick = stickOf(item);
        if (stick == nullptr || !isLit(item))
            return item;
        if (stick->isSparkler() && inWater) {
            changed = true;
            return ItemStack::air();
        }
        if (!burns)
            return item;
        const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
        changed = true;
        _burn(item, data == nullptr ? 0 : data->mMaxDurability);
        return item;
    };

    for (int slot = 0; slot < (int) inventory.getContents().size(); ++slot) {
        bool changed = false;
        ItemStack item = tick(inventory.getContents()[(size_t) slot], changed);
        if (!changed)
            continue;
        inventory.setItem(slot, std::move(item));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }

    bool changed = false;
    ItemStack offhand = tick(inventory.getOffhand(), changed);
    if (changed) {
        inventory.setOffhand(std::move(offhand));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
    }
}

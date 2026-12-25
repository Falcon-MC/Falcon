#include "World/Item/ChemistryStickItem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/World.h"

#include <optional>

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

void ChemistryStickItem::tickPlayer(ServerNetworkHandler &owner, ServerPlayer &player, bool inWater) {
    const bool burns = owner.getCurrentTick() % BURN_INTERVAL_TICKS == 0;
    if (!burns && !inWater)
        return;

    if (!owner.getWorldFor(player).getOverworld().isEducationFeaturesEnabled())
        return;

    PlayerInventory &inventory = player.getInventory();

    const auto tick = [&](const ItemStack &item) -> std::optional<ItemStack> {
        if (!isLit(item))
            return std::nullopt;
        const ChemistryStickItem *stick = stickOf(item);
        if (stick == nullptr)
            return std::nullopt;
        if (stick->isSparkler() && inWater)
            return ItemStack::air();
        if (!burns)
            return std::nullopt;
        const ItemData *data = ItemDataTable::find(item.mDefinition->getIdentifier());
        ItemStack updated = item;
        _burn(updated, data == nullptr ? 0 : data->mMaxDurability);
        return updated;
    };

    const auto &contents = inventory.getContents();
    for (int slot = 0; slot < (int) contents.size(); ++slot) {
        auto item = tick(contents[(size_t) slot]);
        if (!item)
            continue;
        inventory.setItem(slot, std::move(*item));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }

    if (auto offhand = tick(inventory.getOffhand())) {
        inventory.setOffhand(std::move(*offhand));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
    }
}

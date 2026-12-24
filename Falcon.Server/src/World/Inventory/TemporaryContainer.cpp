#include "World/Inventory/TemporaryContainer.h"

#include "World/Inventory/PlayerInventory.h"
#include "Protocol/Types/ContainerSlotType.h"

namespace {
    void collect(ItemStack item, std::vector<ItemStack> &out) {
        if (!item.isAir())
            out.push_back(std::move(item));
    }
}

std::vector<ItemStack> TemporaryContainer::take(PlayerInventory &inventory, ContainerType type) {
    std::vector<ItemStack> taken;
    switch (type) {
        case ContainerType::Anvil:
            for (int slot = 0; slot < PlayerInventory::ANVIL_SIZE; ++slot) {
                collect(inventory.getAnvilItem(slot), taken);
                inventory.setAnvilItem(slot, ItemStack::air());
            }
            break;
        case ContainerType::Cartography:
            for (int slot = 0; slot < PlayerInventory::CARTOGRAPHY_SIZE; ++slot) {
                collect(inventory.getCartographyItem(slot), taken);
                inventory.setCartographyItem(slot, ItemStack::air());
            }
            break;
        case ContainerType::Grindstone:
            for (int index = 0; index < PlayerInventory::GRINDSTONE_SIZE; ++index) {
                collect(inventory.getGrindstoneItem(index), taken);
                inventory.setGrindstoneItem(index, ItemStack::air());
            }
            break;
        case ContainerType::Loom:
            for (int index = 0; index < PlayerInventory::LOOM_SIZE; ++index) {
                collect(inventory.getLoomItem(index), taken);
                inventory.setLoomItem(index, ItemStack::air());
            }
            break;
        case ContainerType::SmithingTable:
            for (int index = 0; index < PlayerInventory::SMITHING_SIZE; ++index) {
                collect(inventory.getSmithingItem(index), taken);
                inventory.setSmithingItem(index, ItemStack::air());
            }
            break;
        case ContainerType::Stonecutter:
            collect(inventory.getStonecutterInput(), taken);
            inventory.setStonecutterInput(ItemStack::air());
            break;
        case ContainerType::Trade:
            for (int slot = 0; slot < PlayerInventory::TRADE_SIZE; ++slot) {
                collect(inventory.getTradeItem(slot), taken);
                inventory.setTradeItem(slot, ItemStack::air());
            }
            break;
        case ContainerType::CompoundCreator:
        case ContainerType::ElementConstructor:
        case ContainerType::MaterialReducer:
            for (ItemStack &item: inventory.takeChemistryItems())
                taken.push_back(std::move(item));
            break;
        default:
            break;
    }
    return taken;
}

std::vector<ItemStack> TemporaryContainer::takeAll(PlayerInventory &inventory, Scope scope) {
    std::vector<ItemStack> taken;
    for (int slot = 0; slot < PlayerInventory::CRAFTING_SIZE; ++slot) {
        collect(inventory.getCraftingItem(slot), taken);
        inventory.setCraftingItem(slot, ItemStack::air());
    }
    for (int slot = 0; slot < PlayerInventory::CRAFTING_TABLE_SIZE; ++slot) {
        collect(inventory.getCraftingTableItem(slot), taken);
        inventory.setCraftingTableItem(slot, ItemStack::air());
    }
    for (const ContainerType type:
         {ContainerType::Anvil, ContainerType::Cartography, ContainerType::CompoundCreator,
          ContainerType::ElementConstructor, ContainerType::MaterialReducer, ContainerType::Grindstone,
          ContainerType::Loom, ContainerType::SmithingTable, ContainerType::Stonecutter}) {
        for (ItemStack &item: take(inventory, type))
            taken.push_back(std::move(item));
    }

    if (scope == Scope::PlayerDied) {
        for (ItemStack &item: take(inventory, ContainerType::Trade))
            taken.push_back(std::move(item));
    } else if (scope == Scope::PlayerLeft) {
        if (!inventory.getCursor().isAir()) {
            taken.push_back(inventory.getCursor());
            inventory.setCursor(ItemStack::air());
        }
    }

    if (!inventory.getBeaconPayment().isAir()) {
        taken.push_back(inventory.getBeaconPayment());
        inventory.setBeaconPayment(ItemStack::air());
    }
    for (const ContainerSlotType type: {ContainerSlotType::EnchantingInput, ContainerSlotType::EnchantingMaterial}) {
        ItemStack *slot = inventory.resolveSlot(type, 0);
        if (slot == nullptr || slot->isAir())
            continue;

        taken.push_back(*slot);
        *slot = ItemStack::air();
    }
    return taken;
}

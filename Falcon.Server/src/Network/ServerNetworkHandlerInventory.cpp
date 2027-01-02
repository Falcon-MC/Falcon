#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/Item.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemDurability.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/StringToItemParser.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/StartGameTypes.h"

#include <algorithm>
#include <random>
#include <utility>
#include <vector>

void ServerNetworkHandler::startPlayerItemCooldown(ServerPlayer &player, const std::string &category,
                                                   int32_t durationTicks) {
    player.startCooldown(category, mCurrentTick, durationTicks);
}

ItemStack ServerNetworkHandler::createItemStack(const std::string &identifier, int32_t count) {
    ItemStack stack;
    if (identifier.empty())
        return stack;

    Item item;
    if (!StringToItemParser::getInstance().parse(identifier, item))
        return stack;
    // air has a definition: a stack made of it fills a slot the client shows empty
    if (item.getIdentifier() == BlockNames::AIR)
        return stack;

    stack.mDefinition = mItemDefinitions.getDefinition(item.getIdentifier());
    stack.mBlockDefinition = mBlockDefinitions.getDefinition(item.getIdentifier());
    stack.mCount = count < 1 ? 1 : count;
    return stack;
}

void ServerNetworkHandler::setPlayerEquipment(ServerPlayer &player, const std::string &slot, const std::string &typeId,
                                              int32_t amount, int32_t damage, const Tag &dynamicProperties) {
    ItemStack stack = createItemStack(typeId, amount);
    if (!stack.isAir()) {
        stack.mDamage = damage < 0 ? 0 : damage;

        if (!dynamicProperties.isEmpty()) {
            if (!stack.mTag.isCompound())
                stack.mTag = Tag::ofCompound();
            stack.mTag.put("DynamicProperties", dynamicProperties);
        }
    }

    PlayerInventory &inventory = player.getInventory();
    if (slot == "Head") {
        inventory.setArmor(PlayerInventory::ARMOR_HEAD, stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, PlayerInventory::ARMOR_HEAD);
    } else if (slot == "Chest") {
        inventory.setArmor(PlayerInventory::ARMOR_TORSO, stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, PlayerInventory::ARMOR_TORSO);
    } else if (slot == "Legs") {
        inventory.setArmor(PlayerInventory::ARMOR_LEGS, stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, PlayerInventory::ARMOR_LEGS);
    } else if (slot == "Feet") {
        inventory.setArmor(PlayerInventory::ARMOR_FEET, stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, PlayerInventory::ARMOR_FEET);
    } else if (slot == "Offhand") {
        inventory.setOffhand(stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
        InventoryHandler::sendOffhandContent(*this, player);
    } else {
        inventory.setItemInHand(stack);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    }
}

void ServerNetworkHandler::damagePlayerHeldItem(ServerPlayer &player, int32_t amount) {
    if (amount <= 0 || player.isCreative())
        return;

    PlayerInventory &inventory = player.getInventory();
    ItemStack held = inventory.getItemInHand();
    if (!ItemDurability::apply(&player, held, amount))
        return;

    if (held.isAir())
        playLevelSound(getLevelFor(player), LevelSoundEvent::BREAK, player.getPosition(), "minecraft:player");
    inventory.setItemInHand(std::move(held));

    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
}

int32_t ServerNetworkHandler::repairWithMending(ServerPlayer &player, int32_t xp) {
    struct MendingSlot {
        InventoryManager::InventoryId mInventory;
        int32_t mSlot;
        ItemStack mItem;
    };

    PlayerInventory &inventory = player.getInventory();
    std::vector<MendingSlot> candidates;

    const auto consider = [&](InventoryManager::InventoryId id, int32_t slot, const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return;

        const ItemData *itemData = ItemDataTable::find(item.mDefinition->getIdentifier());
        if (itemData == nullptr || itemData->mMaxDurability <= 0 || item.mDamage <= 0)
            return;

        if (ItemEnchantments::getLevel(item, EnchantmentIds::MENDING) > 0)
            candidates.push_back({id, slot, item});
    };

    consider(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot(), inventory.getItemInHand());
    consider(InventoryManager::InventoryId::Offhand, 0, inventory.getOffhand());
    for (int32_t slot = 0; slot < PlayerInventory::ARMOR_SIZE; slot++)
        consider(InventoryManager::InventoryId::Armor, slot, inventory.getArmor(slot));

    if (candidates.empty())
        return xp;

    static std::mt19937 mendingRng(0x85EBCA6Bu);
    MendingSlot &chosen = candidates[mendingRng() % candidates.size()];

    const int32_t repaired = std::min(chosen.mItem.mDamage, xp * 2);
    chosen.mItem.mDamage -= repaired;
    xp -= (repaired + 1) / 2;

    if (chosen.mInventory == InventoryManager::InventoryId::Offhand)
        inventory.setOffhand(std::move(chosen.mItem));
    else if (chosen.mInventory == InventoryManager::InventoryId::Armor)
        inventory.setArmor(chosen.mSlot, std::move(chosen.mItem));
    else
        inventory.setItemInHand(std::move(chosen.mItem));

    player.getInventoryManager().syncSlot(chosen.mInventory, chosen.mSlot);
    return xp;
}

void ServerNetworkHandler::setContainerSlot(ServerPlayer &player, int32_t slot, const std::string &typeId,
                                            int32_t amount, const Tag &dynamicProperties) {
    ItemStack stack = createItemStack(typeId, amount);
    if (!stack.isAir() && !dynamicProperties.isEmpty()) {
        if (!stack.mTag.isCompound())
            stack.mTag = Tag::ofCompound();
        stack.mTag.put("DynamicProperties", dynamicProperties);
    }

    PlayerInventory &inventory = player.getInventory();
    if (slot < 0 || slot >= PlayerInventory::CONTAINER_SIZE)
        return;

    inventory.setItem(slot, stack);
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
}

// the server closes them: a client takes a close marked as its own for an answer it never asked, and keeps the screen
void ServerNetworkHandler::closeContainersAt(Level &level, const Vector3i &position) {
    Vector3i twin = position;
    if (ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
        chest != nullptr && chest->isPaired())
        twin = chest->getPairPosition();

    for (auto &entry: getPlayers()) {
        ServerPlayer &player = entry.second;
        if (&getLevelFor(player) != &level)
            continue;

        InventoryManager &manager = player.getInventoryManager();
        if (manager.isContainerOpen()) {
            const Vector3i &open = manager.getContainerPosition();
            if (open == position || open == twin)
                manager.onCurrentWindowRemove();
        }
        if (manager.isFurnaceOpen() && manager.getFurnacePosition() == position)
            manager.onCurrentWindowRemove();
    }
}

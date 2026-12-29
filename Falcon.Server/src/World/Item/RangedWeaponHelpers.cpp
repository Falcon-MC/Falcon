#include "World/Item/RangedWeaponHelpers.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"

#include <algorithm>

namespace RangedWeaponHelpers {
    const char *ARROW_IDENTIFIER = "minecraft:arrow";
    const char *ARROW_ACTOR = "minecraft:arrow";

    namespace {
        bool isArrowStack(const ItemStack &stack) {
            return !stack.isAir() && stack.mDefinition != nullptr
                   && stack.mDefinition->getIdentifier() == ARROW_IDENTIFIER;
        }
    }

    bool hasFiniteResources(const ServerPlayer &player) {
        const int32_t gameType = player.getGameType();
        return gameType == (int32_t) GameType::Survival || gameType == (int32_t) GameType::Adventure;
    }

    int findArrowSlot(const ServerPlayer &player) {
        const PlayerInventory &inventory = player.getInventory();
        if (isArrowStack(inventory.getOffhand()))
            return OFFHAND_SLOT;

        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; ++slot) {
            if (isArrowStack(inventory.getItem(slot)))
                return slot;
        }
        return -1;
    }

    const ItemStack &ammunitionAt(const ServerPlayer &player, int slot) {
        const PlayerInventory &inventory = player.getInventory();
        return slot == OFFHAND_SLOT ? inventory.getOffhand() : inventory.getItem(slot);
    }

    void consumeAmmunitionAt(ServerNetworkHandler &owner, ServerPlayer &player, int slot) {
        PlayerInventory &inventory = player.getInventory();
        ItemStack ammunition = ammunitionAt(player, slot);
        --ammunition.mCount;
        if (ammunition.mCount <= 0)
            ammunition = ItemStack::air();

        if (slot == OFFHAND_SLOT) {
            inventory.setOffhand(std::move(ammunition));
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
            InventoryHandler::sendOffhandContent(owner, player);
            return;
        }

        inventory.setItem(slot, std::move(ammunition));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
    }

    float chargeForce(int32_t elapsedTicks, float maxForce) {
        const float p = (float) elapsedTicks / 20.0f;
        return std::min((p * p + p * 2.0f) / 3.0f, 1.0f) * maxForce;
    }
}

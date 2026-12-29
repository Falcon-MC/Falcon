#pragma once

#include "World/Inventory/PlayerInventory.h"

#include <cstdint>

class ServerNetworkHandler;
class ServerPlayer;

namespace RangedWeaponHelpers {
    extern const char *ARROW_IDENTIFIER;
    extern const char *ARROW_ACTOR;

    const int OFFHAND_SLOT = PlayerInventory::CONTAINER_SIZE;

    bool hasFiniteResources(const ServerPlayer &player);

    int findArrowSlot(const ServerPlayer &player);

    const ItemStack &ammunitionAt(const ServerPlayer &player, int slot);

    void consumeAmmunitionAt(ServerNetworkHandler &owner, ServerPlayer &player, int slot);

    float chargeForce(int32_t elapsedTicks, float maxForce);
}

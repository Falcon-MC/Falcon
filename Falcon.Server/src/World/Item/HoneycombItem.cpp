#include "World/Item/HoneycombItem.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/CopperSystem.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Types/StartGameTypes.h"

FALCON_REGISTER_ITEM(HoneycombItem, 101);

HoneycombItem::HoneycombItem(const Item &base) : Item(base) {}

bool HoneycombItem::matches(const std::string &identifier) {
    return identifier == "minecraft:honeycomb";
}

bool HoneycombItem::getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const {
    (void) face;
    changed = clicked;
    return true;
}

bool HoneycombItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                 const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const {
    (void) face;
    (void) clickPosition;

    Level &level = owner.getLevelFor(player);
    const BlockState clicked = level.getBlockState(blockPosition.x, blockPosition.y, blockPosition.z);
    const std::string waxed = CopperSystem::waxedOf(clicked.mName);
    if (waxed.empty())
        return false;

    CopperSystem::replaceWithPair(owner, level, blockPosition, clicked, waxed);

    owner.broadcastLevelEvent(
            level, CopperSystem::WAX_ON_EVENT,
            Vector3f((float) blockPosition.x + 0.5f, (float) blockPosition.y + 0.5f, (float) blockPosition.z + 0.5f),
            0);

    player.consumeOneHeldItem();

    return true;
}

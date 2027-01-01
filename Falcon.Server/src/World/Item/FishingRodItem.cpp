#include "World/Item/FishingRodItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM(FishingRodItem, 90);

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/FishingHookActor.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"

namespace {
    // the line a rod holds, on the item: the client takes the hook away when the rod in hand doesn't name it
    const char *const TAG_HOOK_ID = "FishingHookId";

    // hookId 0 takes the line off the rod
    void tieHook(ServerPlayer &player, int64_t hookId) {
        ItemStack rod = player.getInventory().getItemInHand();
        if (rod.isAir() || rod.mDefinition == nullptr || !FishingRodItem::matches(rod.mDefinition->getIdentifier()))
            return;
        if (hookId != 0) {
            if (!rod.mTag.isCompound())
                rod.mTag = Tag::ofCompound();
            rod.mTag.putLong(TAG_HOOK_ID, hookId);
        } else if (!rod.mTag.isCompound() || !rod.mTag.remove(TAG_HOOK_ID)) {
            return;
        } else if (rod.mTag.isEmpty()) {
            rod.mTag = Tag();
        }
        player.getInventory().setItemInHand(std::move(rod));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                              player.getInventory().getSelectedSlot());
    }
}

FishingRodItem::FishingRodItem(const Item &base) : Item(base) {}

bool FishingRodItem::matches(const std::string &identifier) {
    return identifier == IDENTIFIER;
}

FishingHookActor *FishingRodItem::_findHook(ServerNetworkHandler &owner, const ServerPlayer &player) {
    for (auto &entry: owner.getActorMap()) {
        FishingHookActor *hook = dynamic_cast<FishingHookActor *>(entry.second.get());
        if (hook != nullptr && hook->isOwnedBy(player))
            return hook;
    }
    return nullptr;
}

bool FishingRodItem::onUse(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    (void) item;

    FishingHookActor *hook = _findHook(owner, player);
    if (hook != nullptr) {
        const int32_t durability = hook->retrieve(owner, player);
        tieHook(player, 0);
        if (durability > 0)
            owner.damagePlayerHeldItem(player, durability);
        return true;
    }

    ServerActor *spawned = owner.spawnActor(owner.getLevelFor(player), FishingHookActor::IDENTIFIER,
                                            player.getPosition(), [&](ServerActor &actor) {
                                                FishingHookActor *created = dynamic_cast<FishingHookActor *>(&actor);
                                                if (created != nullptr)
                                                    created->cast(owner, player);
                                            });
    if (spawned == nullptr)
        return false;
    tieHook(player, spawned->getUniqueId());

    owner.playLevelSound(owner.getLevelFor(player), LevelSoundEvent::THROW, player.getPosition(), "minecraft:player");
    return true;
}

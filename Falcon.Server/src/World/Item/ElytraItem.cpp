#include "World/Item/ElytraItem.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemDurability.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"

#include <utility>

namespace {
    // slower than this the glide forgets its fall, down to one block
    const float GLIDE_FALL_RESET_SPEED = -0.5f;
    const float GLIDE_FALL_DISTANCE = 1.0f;
    const int64_t GAME_EVENT_INTERVAL = 10;
    // a point on the nineteenth tick of a glide, then every second
    const int64_t WEAR_INTERVAL = 20;
    const int64_t WEAR_TICK = 18;
}

bool ElytraItem::isWearingElytra(const ServerPlayer &player) {
    const ItemStack &chestplate = player.getInventory().getArmor(PlayerInventory::ARMOR_TORSO);
    return !chestplate.isAir() && chestplate.mDefinition != nullptr
           && chestplate.mDefinition->getIdentifier() == IDENTIFIER;
}

void ElytraItem::tickGliding(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.getFlags().get(ActorFlag::Gliding)) {
        player.endGlide();
        return;
    }

    const auto stopGliding = [&owner, &player]() {
        player.getFlags().set(ActorFlag::Gliding, false);
        owner._sendEntityData(player);
    };

    if (!isWearingElytra(player)) {
        stopGliding();
        return;
    }

    const int64_t currentTick = owner.getCurrentTick();
    const int64_t glided = currentTick - player.trackGlideStart(currentTick);
    if (glided % GAME_EVENT_INTERVAL == 0)
        owner.getLevelFor(player).postGameEvent(GameEvents::ELYTRA_GLIDE, player.getPosition(), &player);

    if (player.getMotion().y > GLIDE_FALL_RESET_SPEED) {
        player.setHighestPosition(player.getPosition().y + GLIDE_FALL_DISTANCE);
        player.updateFallDistance();
    }

    if (player.isCreative() || glided % WEAR_INTERVAL != WEAR_TICK)
        return;

    PlayerInventory &inventory = player.getInventory();
    ItemStack chestplate = inventory.getArmor(PlayerInventory::ARMOR_TORSO);
    const ItemData *data = ItemDataTable::find(chestplate.mDefinition->getIdentifier());
    if (data == nullptr || data->mMaxDurability <= 0)
        return;

    // the last point is never worn: with it alone the elytra no longer carries
    const bool worn = chestplate.mDamage + 1 < data->mMaxDurability
                      && ItemDurability::apply(&player, chestplate, 1, true);
    if (chestplate.mDamage + 1 >= data->mMaxDurability)
        stopGliding();
    if (!worn)
        return;
    inventory.setArmor(PlayerInventory::ARMOR_TORSO, std::move(chestplate));
    player.getInventoryManager().syncContents(InventoryManager::InventoryId::Armor);
    InventoryHandler::sendArmorContent(owner, player);
}

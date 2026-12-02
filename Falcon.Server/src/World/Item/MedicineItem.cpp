#include "World/Item/MedicineItem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

FALCON_REGISTER_ITEM(MedicineItem, 100);

bool MedicineItem::matches(const std::string &identifier) {
    return identifier == "minecraft:medicine";
}

bool MedicineItem::curedEffect(int32_t data, MobEffectId &effect) {
    switch (data) {
        case 0:
            effect = MobEffectId::Blindness;
            return true;
        case 1:
            effect = MobEffectId::Weakness;
            return true;
        case 2:
            effect = MobEffectId::Poison;
            return true;
        case 3:
            effect = MobEffectId::Nausea;
            return true;
        default:
            return false;
    }
}

bool MedicineItem::canConsume(ServerNetworkHandler &, ServerPlayer &player, const ItemStack &item) const {
    MobEffectId effect = MobEffectId::Blindness;
    return curedEffect(item.mDamage, effect) && player.hasEffect(effect);
}

void MedicineItem::onConsumed(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item) const {
    MobEffectId effect = MobEffectId::Blindness;
    if (curedEffect(item.mDamage, effect))
        player.removeEffect(effect);
    owner.getLevelFor(player).postGameEvent(GameEvents::DRINK, player.getEyePosition(), &player);
}

#include "World/Actor/Mob/Neutral/DolphinActor.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Player/ServerPlayer.h"

FALCON_REGISTER_ACTOR(DolphinActor, DolphinActor::IDENTIFIER);

bool DolphinActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (NeutralActor::onInteract(owner, player))
        return true;

    const json::Value *bribe = getComponent("minecraft:bribeable");
    if (bribe == nullptr || !BehaviorItems(bribe->get("bribe_items")).contains(player.getInventory().getItemInHand()))
        return false;

    player.consumeOneHeldItem();
    if (!getFlags().get(ActorFlag::Bribed)) {
        getFlags().set(ActorFlag::Bribed, true);
        owner.syncActorFlags(*this);
    }
    owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);
    return true;
}

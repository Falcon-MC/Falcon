#include "World/Item/BalloonItem.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/BalloonActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Level/Block/FenceBlock.h"
#include "World/Level/Block/WallBlock.h"
#include "World/Level/Level.h"

FALCON_REGISTER_ITEM(BalloonItem, 100);

bool BalloonItem::matches(const std::string &identifier) {
    return identifier == "minecraft:balloon";
}

bool BalloonItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                               const Vector3i &blockPosition, int32_t, const Vector3f &) const {
    Level &level = owner.getLevelFor(player);
    const std::string &name = level.getBlockState(blockPosition.x, blockPosition.y, blockPosition.z).mName;
    if (!FenceBlock::matches(name) && !WallBlock::matches(name))
        return false;
    if (!BalloonActor::tieToFence(owner, level, blockPosition, item))
        return false;
    player.consumeOneHeldItem();
    return true;
}

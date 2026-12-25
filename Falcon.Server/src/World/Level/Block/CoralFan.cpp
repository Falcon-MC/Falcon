#include "World/Level/Block/CoralFan.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/CoralBlock.h"
#include "World/Level/Level.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"

FALCON_REGISTER_BLOCK(CoralFan, 185);

bool CoralFan::matches(const std::string &identifier) {
    return CoralBlock::isLiveCoral(identifier) && !CoralBlock::matches(identifier);
}

void CoralFan::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
    (void) owner;

    CoralBlock::dieWithoutWater(level, position, state);
}

void CoralFan::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                        const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    WallAttachedBlock::onPlaced(owner, player, position, state, usedItem, blockFace);

    CoralBlock::scheduleDeathCheck(owner.getLevelFor(player), position);
}

void CoralFan::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state) const {
    WallAttachedBlock::onNeighbourChanged(owner, level, position, state);

    if (level.getBlockState(position.x, position.y, position.z).mName == state.mName)
        CoralBlock::scheduleDeathCheck(level, position);
}

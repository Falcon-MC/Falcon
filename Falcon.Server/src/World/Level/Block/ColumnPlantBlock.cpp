#include "World/Level/Block/ColumnPlantBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Level/Level.h"

void ColumnPlantBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                          const BlockState &state) const {
    (void) owner;
    if (!canSurvive(level, position, state))
        level.scheduleUpdate(position, 1);
}

void ColumnPlantBlock::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                         const BlockState &state) const {
    if (!canSurvive(level, position, state))
        BlockActionHandler::destroyBlock(owner, level, position, state, dropsWithoutSupport(), ItemStack::air());
}

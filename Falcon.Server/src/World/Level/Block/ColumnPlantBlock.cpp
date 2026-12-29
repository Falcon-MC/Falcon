#include "World/Level/Block/ColumnPlantBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"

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

bool ColumnPlantBlock::trimToAge(Level &level, const Vector3i &position, const BlockState &state,
                                 const char *ageState, int32_t maxAge) {
    if (state.mStates.getInt(ageState, 0) >= maxAge)
        return false;

    level.setBlock(position, DecorationSupport::withState(state, ageState, maxAge), false);
    return true;
}

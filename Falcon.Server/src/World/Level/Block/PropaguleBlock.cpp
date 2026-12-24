#include "World/Level/Block/PropaguleBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(PropaguleBlock, 327);

namespace {
    const char *const HANGING = "hanging";

    bool isHanging(const BlockState &state) {
        return state.mStates.getByte(HANGING, 0) != 0;
    }
}

bool PropaguleBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:mangrove_propagule";
}

BlockState PropaguleBlock::applyPlacementOrientation(const BlockState &state,
                                                     const BlockPlacementContext &context) const {
    (void) context;
    Tag states = state.mStates;
    states.putByte(HANGING, 0);
    return BlockState(state.mName, states);
}

bool PropaguleBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    if (!isHanging(state))
        return PlantBlock::canSurvive(level, position, state);

    const BlockState *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    return above == nullptr || above->mName == BlockNames::MANGROVE_LEAVES;
}

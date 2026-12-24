#include "World/Level/Block/LanternBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(LanternBlock, 200);

namespace {
    const char *const HANGING = "hanging";
}

bool LanternBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:lantern" || identifier == "minecraft:soul_lantern"
           || BlockIdentifier::endsWith(identifier, "copper_lantern");
}

// stands when it can, unless the ceiling was clicked
BlockState LanternBlock::applyPlacementOrientation(const BlockState &state,
                                                   const BlockPlacementContext &context) const {
    using namespace PlacementOrientation;

    if (context.mLevel == nullptr)
        return Block::applyPlacementOrientation(state, context);

    const bool hanging = !BlockSupport::isHeldFrom(*context.mLevel, context.mBlockPosition, FACE_DOWN)
                         || (context.mFace == FACE_DOWN
                             && BlockSupport::isHeldFrom(*context.mLevel, context.mBlockPosition, FACE_UP));
    Tag states = state.mStates;
    states.putByte(HANGING, hanging ? 1 : 0);
    return BlockState(state.mName, states);
}

bool LanternBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;
    return BlockSupport::isHeldFrom(level, position,
                                    state.mStates.getByte(HANGING, 0) != 0 ? FACE_UP : FACE_DOWN);
}

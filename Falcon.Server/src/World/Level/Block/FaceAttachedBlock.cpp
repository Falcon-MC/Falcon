#include "World/Level/Block/FaceAttachedBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/OrientationHelpers.h"
#include "World/Level/Block/Components/BlockPlacementComponent.h"
#include "World/Level/Block/Components/PlacementOrientation.h"

FALCON_REGISTER_BLOCK(FaceAttachedBlock, 210);

bool FaceAttachedBlock::matches(const std::string &identifier) {
    return BlockIdentifier::endsWithAny(identifier, {"_amethyst_bud", "_cluster"});
}

BlockState FaceAttachedBlock::applyPlacementOrientation(const BlockState &state,
                                                        const BlockPlacementContext &context) const {
    BlockState result = Block::applyPlacementOrientation(state, context);
    Tag states = result.mStates;
    OrientationHelpers::setFacingDirection(states, context.mFace);
    return BlockState(result.mName, states);
}

bool FaceAttachedBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    const int face = PlacementOrientation::faceFromName(state.mStates.getString("minecraft:block_face", ""));
    return face < 0 || BlockSupport::isHeldFrom(level, position, face ^ 1);
}

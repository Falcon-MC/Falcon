#include "World/Level/Block/TorchBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/OrientationHelpers.h"
#include "World/Level/Block/Components/BlockPlacementComponent.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(TorchBlock, 170);

bool TorchBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:torch" || BlockIdentifier::startsWith(identifier, "minecraft:colored_torch_")
           || BlockIdentifier::endsWith(identifier, "_torch");
}

BlockState TorchBlock::applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const {
    using namespace PlacementOrientation;

    BlockState result = Block::applyPlacementOrientation(state, context);
    Tag states = result.mStates;
    const int facing = context.mFace >= FACE_NORTH ? context.mFace : FACE_UP;
    OrientationHelpers::setFacingDirection(states, facing);
    return BlockState(result.mName, states);
}

void TorchBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
    (void) owner;
    if (state.mStates.getString("torch_facing_direction", "") != "unknown"
        || BlockIdentifier::equalsAny(state.mName, {"minecraft:soul_torch", "minecraft:redstone_torch",
                                                    "minecraft:unlit_redstone_torch"}))
        return;

    BlockState turned = state;
    for (const char *side: {"west", "east", "north", "top"}) {
        turned.mStates.putString("torch_facing_direction", side);
        if (canSurvive(level, position, turned))
            break;
    }
    level.setBlock(position, BlockState(state.mName, turned.mStates), false);
}

bool TorchBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    const int face = blockFace >= PlacementOrientation::FACE_NORTH ? blockFace : PlacementOrientation::FACE_UP;
    const Vector3i supportPosition = BlockSupport::supportOf(position, face);
    const BlockState support = level.getBlockState(supportPosition.x, supportPosition.y, supportPosition.z);
    return BlockSupport::isAttachable(support, face);
}

bool TorchBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;

    int face = FACE_UP;
    if (state.mStates.contains("torch_facing_direction"))
        face = faceFromTorchFacing(state.mStates.getString("torch_facing_direction", "top"));
    else if (state.mStates.contains("facing_direction"))
        face = state.mStates.getInt("facing_direction", FACE_UP);

    return canPlaceAt(level, position, face);
}

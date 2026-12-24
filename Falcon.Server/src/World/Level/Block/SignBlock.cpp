#include "World/Level/Block/SignBlock.h"

#include "World/Level/Block/Actor/SignBlockActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/OrientationHelpers.h"
#include "World/Level/Block/SignEditing.h"

#include <cmath>

FALCON_REGISTER_BLOCK(SignBlock, 186);

bool SignBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:standing_sign"
           || BlockIdentifier::endsWithAny(identifier, {"_standing_sign", "_hanging_sign"});
}

namespace {
    constexpr const char *STANDING_SUFFIX = "standing_sign";
    constexpr const char *WALL_SUFFIX = "wall_sign";
    constexpr const char *HANGING_SUFFIX = "_hanging_sign";
    constexpr const char *HANGING = "hanging";

    // on the side of a block the sign hangs from its own bracket, across the wall, its front to the player
    BlockState hungOnWall(const BlockState &state, const BlockPlacementContext &context) {
        using namespace PlacementOrientation;

        const float yaw = context.mYaw * 0.017453292f;
        const bool northOrSouth = context.mFace == FACE_NORTH || context.mFace == FACE_SOUTH;
        const int facing = northOrSouth ? (std::sin(yaw) >= 0.0f ? FACE_EAST : FACE_WEST)
                                        : (std::cos(yaw) >= 0.0f ? FACE_NORTH : FACE_SOUTH);

        Tag states = state.mStates;
        states.putByte(HANGING, 0);
        states.putInt("facing_direction", facing);
        return BlockState(state.mName, states);
    }
}

BlockState SignBlock::applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const {
    using namespace PlacementOrientation;

    if (context.mFace >= FACE_NORTH && BlockIdentifier::endsWith(state.mName, HANGING_SUFFIX))
        return hungOnWall(state, context);

    if (context.mFace < FACE_NORTH || !BlockIdentifier::endsWith(state.mName, STANDING_SUFFIX))
        return Block::applyPlacementOrientation(state, context);

    const std::string wall = state.mName.substr(0, state.mName.size() - std::string(STANDING_SUFFIX).size())
                             + WALL_SUFFIX;
    const Tag *defaults = BlockPaletteRegistry::getInstance().getDefaultStates(wall);
    if (defaults == nullptr)
        return Block::applyPlacementOrientation(state, context);

    Tag states = *defaults;
    OrientationHelpers::setFacingDirection(states, context.mFace);
    return BlockState(wall, states);
}

// a hanging sign on its bracket needs nothing
bool SignBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;

    if (BlockIdentifier::endsWith(state.mName, HANGING_SUFFIX))
        return state.mStates.getByte(HANGING, 0) == 0 || BlockSupport::isHeldFrom(level, position, FACE_UP);
    return BlockSupport::isHeldFrom(level, position, FACE_DOWN);
}

bool SignBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                           const BlockState &state) const {
    return SignEditing::interact(owner, player, position, state);
}

void SignBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                         const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    (void) state;
    (void) blockFace;
    SignEditing::onPlaced(owner, player, position, usedItem);
}

const char *SignBlock::getBlockActorId() const {
    return SignBlockActor::BLOCK_ACTOR_ID;
}

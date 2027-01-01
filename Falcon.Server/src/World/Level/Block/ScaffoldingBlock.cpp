#include "World/Level/Block/ScaffoldingBlock.h"

#include "World/Actor/Actor.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(ScaffoldingBlock, 370);

#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"

using namespace PlacementHelpers;

namespace {
    const char *STABILITY_CHECK = "stability_check";
    const char *STABILITY = "stability";
    const char *BOTTOM = "bottom";
    const int UNSTABLE_STABILITY = 7;
    const float SUPPORT_EPSILON = 0.000001f;

    // the game draws the bottom frame over a block that neither supports it nor is scaffolding
    bool showsBottom(const BlockState &below, const std::string &identifier) {
        return below.mName != identifier && !DecorationSupport::isSolid(below);
    }
}

bool ScaffoldingBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:scaffolding";
}

Vector3i ScaffoldingBlock::resolvePlacementPosition(Level &level, const Vector3i &position, int blockFace) const {
    if (blockFace != PlacementOrientation::FACE_UP)
        return position;

    Vector3i resolved = position;
    while (resolved.y <= level.getMaxY() && stateAt(level, resolved).mName == getIdentifier())
        resolved.y++;

    return resolved;
}

bool ScaffoldingBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    using namespace PlacementOrientation;

    if (LiquidView(stateAt(level, position)).isLava())
        return false;

    const BlockState clicked = stateAt(level, BlockSupport::supportOf(position, blockFace));
    const BlockState below = belowOf(level, position);
    if (clicked.mName == getIdentifier() || below.mName == getIdentifier() || DecorationSupport::isAir(below)
        || DecorationSupport::isSolid(below))
        return true;

    for (int side = FACE_NORTH; side <= FACE_EAST; ++side) {
        if (side == blockFace)
            continue;

        if (stateAt(level, relativePosition(position, side)).mName == getIdentifier())
            return true;
    }

    return false;
}

void ScaffoldingBlock::onPlacing(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 BlockState &state) const {
    (void) owner;

    if (!state.mStates.contains(STABILITY_CHECK))
        return;

    Tag states = state.mStates;
    states.putByte(STABILITY_CHECK, 1);
    if (states.contains(BOTTOM))
        states.putByte(BOTTOM, showsBottom(belowOf(level, position), state.mName) ? 1 : 0);
    state = BlockState(state.mName, states);
}

void ScaffoldingBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    (void) state;
    (void) usedItem;
    (void) blockFace;

    if (position.y == owner.getLevelFor(player).getMaxY())
        PlayerAchievements::award(owner, player, AchievementId::TopOfTheWorld);
}

BlockState ScaffoldingBlock::_supported(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;

    const BlockState below = belowOf(level, position);
    int stability = DecorationSupport::isSolid(below) ? 0 : UNSTABLE_STABILITY;
    for (int face = FACE_DOWN; stability > 0 && face <= FACE_EAST; ++face) {
        if (face == FACE_UP)
            continue;

        const BlockState side = stateAt(level, relativePosition(position, face));
        if (side.mName != state.mName)
            continue;

        const int sideStability = side.mStates.getInt(STABILITY, UNSTABLE_STABILITY);
        if (sideStability < stability)
            stability = face == FACE_DOWN ? sideStability : sideStability + 1;
    }

    Tag states = state.mStates;
    states.putInt(STABILITY, stability);
    if (states.contains(BOTTOM))
        states.putByte(BOTTOM, showsBottom(below, state.mName) ? 1 : 0);
    return BlockState(state.mName, states);
}

bool ScaffoldingBlock::isUnstable(const BlockState &state) const {
    return state.mStates.getInt(STABILITY, 0) >= UNSTABLE_STABILITY;
}

void ScaffoldingBlock::markChecked(Level &level, const Vector3i &position, const BlockState &state) const {
    if (!state.mStates.contains(STABILITY_CHECK) || state.mStates.getBool(STABILITY_CHECK, false))
        return;
    Tag states = state.mStates;
    states.putByte(STABILITY_CHECK, 1);
    level.setBlock(position, BlockState(state.mName, states), false);
}

void ScaffoldingBlock::onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                       const BlockState &state) const {
    (void) owner;
    if (!state.mStates.contains(STABILITY))
        return;
    const BlockState supported = _supported(level, position, state);
    if (!(supported == state))
        level.setBlock(position, supported, false);
}

void ScaffoldingBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                          const BlockState &state) const {
    if (!state.mStates.contains(STABILITY))
        return;

    const BlockState supported = _supported(level, position, state);
    if (supported == state)
        return;
    // one that loses its support breaks; one not checked since it was placed falls instead
    if (isUnstable(supported) && !isUnstable(state) && state.mStates.getBool(STABILITY_CHECK, false)) {
        BlockActionHandler::destroyBlock(owner, level, position, state, true, ItemStack::air());
        return;
    }

    const bool heard = supported.mStates.getInt(STABILITY, 0) != state.mStates.getInt(STABILITY, 0);
    level.setBlock(position, supported, heard || level.derivedStatesUpdateNeighbours());
}

bool ScaffoldingBlock::getMoverCollisionShapes(const BlockState &state, const Vector3i &position,
                                               const AxisAlignedBB &mover, bool descending,
                                               std::vector<AxisAlignedBB> &shapes) const {
    const float x = (float) position.x;
    const float y = (float) position.y;
    const float z = (float) position.z;
    if (state.mStates.getInt(STABILITY, 0) == UNSTABLE_STABILITY || descending
        || mover.mMinY < y + 1.0f - SUPPORT_EPSILON)
        return true;
    if (mover.mMaxX > x && mover.mMinX < x + 1.0f && mover.mMaxZ > z && mover.mMinZ < z + 1.0f)
        shapes.push_back(AxisAlignedBB(x, y, z, x + 1.0f, y + 1.0f, z + 1.0f));
    return true;
}

bool ScaffoldingBlock::getCollisionShapeAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                                           AxisAlignedBB &shape) const {
    // placement, explosions and block rays keep the table shape
    if (actor == nullptr)
        return false;

    const bool carries = state.mStates.getInt(STABILITY, 0) != UNSTABLE_STABILITY
                         && !actor->getFlags().get(ActorFlag::Sneaking)
                         && actor->getPosition().y >= (float) position.y + 1.0f - SUPPORT_EPSILON;
    shape = carries ? AxisAlignedBB(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f) : AxisAlignedBB(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    return true;
}

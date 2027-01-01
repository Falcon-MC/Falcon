#include "World/Level/Block/WallAttachedBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockPickItem.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/OrientationHelpers.h"
#include "World/Level/Block/Components/BlockPlacementComponent.h"
#include "World/Level/Block/Components/PlacementOrientation.h"

FALCON_REGISTER_BLOCK(WallAttachedBlock, 190);

namespace {
    constexpr const char *FAN_SUFFIX = "_coral_fan";
    constexpr const char *WALL_FAN_SUFFIX = "_coral_wall_fan";
    constexpr const char *CORAL_DIRECTION = "coral_direction";
    constexpr const char *FACING_DIRECTION = "facing_direction";

    // the side a wall fan points to, by coral_direction
    constexpr int FAN_FACES[] = {PlacementOrientation::FACE_WEST, PlacementOrientation::FACE_EAST,
                                 PlacementOrientation::FACE_NORTH, PlacementOrientation::FACE_SOUTH};
}

bool WallAttachedBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:ladder"
           || BlockIdentifier::endsWithAny(identifier, {"_coral_fan", "_coral_wall_fan"})
           || identifier == "minecraft:coral_fan";
}

BlockState WallAttachedBlock::applyPlacementOrientation(const BlockState &state,
                                                        const BlockPlacementContext &context) const {
    using namespace PlacementOrientation;

    if (context.mFace >= FACE_NORTH && BlockIdentifier::endsWith(state.mName, FAN_SUFFIX)) {
        const std::string wall = state.mName.substr(0, state.mName.size() - std::string(FAN_SUFFIX).size())
                                 + WALL_FAN_SUFFIX;
        if (const Tag *defaults = BlockPaletteRegistry::getInstance().getDefaultStates(wall)) {
            Tag states = *defaults;
            for (int direction = 0; direction < 4; ++direction) {
                if (FAN_FACES[direction] == context.mFace)
                    states.putInt(CORAL_DIRECTION, direction);
            }
            return BlockState(wall, states);
        }
    }

    BlockState result = Block::applyPlacementOrientation(state, context);
    Tag states = result.mStates;
    const int facing = context.mFace >= FACE_NORTH ? context.mFace : context.mOppositeFacing;
    OrientationHelpers::setFacingDirection(states, facing);
    return BlockState(result.mName, states);
}

bool WallAttachedBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    using namespace PlacementOrientation;

    int facing = FACE_UP;
    if (state.mStates.contains(CORAL_DIRECTION))
        facing = FAN_FACES[state.mStates.getInt(CORAL_DIRECTION, 0) & 3];
    else if (state.mStates.contains(FACING_DIRECTION)) {
        facing = state.mStates.getInt(FACING_DIRECTION, 0);
        // on no side, nothing holds it
        if (facing < FACE_NORTH)
            return false;
    }

    return facing <= FACE_EAST && BlockSupport::isHeldFrom(level, position, facing ^ 1);
}

std::string WallAttachedBlock::getResourceItem(const BlockState &state) const {
    if (BlockIdentifier::endsWith(state.mName, WALL_FAN_SUFFIX))
        return BlockPickItem::identifierFor(state.mName);
    return state.mName;
}

bool WallAttachedBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                 std::vector<BlockDrop> &drops) const {
    if (!BlockIdentifier::endsWithAny(state.mName, {FAN_SUFFIX, WALL_FAN_SUFFIX}))
        return Block::getDrops(state, tool, fortuneLevel, drops);
    if (hasSilkTouch(tool))
        drops.push_back({getResourceItem(state), 1});
    return true;
}

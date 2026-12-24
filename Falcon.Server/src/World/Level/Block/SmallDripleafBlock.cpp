#include "World/Level/Block/SmallDripleafBlock.h"

#include "World/Level/Block/BigDripleafBlock.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/DoubleBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/LevelGen/Feature/IFeature.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(SmallDripleafBlock, 100);

namespace {
    const char *const STATE_DIRECTION = "minecraft:cardinal_direction";
    const char *const STATE_UPPER = "upper_block_bit";
}

bool SmallDripleafBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::SMALL_DRIPLEAF_BLOCK;
}

// clay or moss anywhere, the other soils of a plant only under water
bool SmallDripleafBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    const BlockState soil = level.getBlockState(position.x, position.y - 1, position.z);
    if (soil.mName == BlockNames::CLAY || soil.mName == BlockNames::MOSS_BLOCK)
        return true;
    return IFeature::isSupportDirt(soil) && level.getLiquidInfo(position.x, position.y, position.z).water;
}

bool SmallDripleafBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    if (DoubleBlock::isUpperHalf(state))
        return DoubleBlock::isComplete(level, position, state);
    return canPlaceAt(level, position, PlacementOrientation::FACE_UP);
}

std::vector<BlockPlacementEntry> SmallDripleafBlock::getPlacementBlocks(Level &level, const Vector3i &position,
                                                                        const BlockState &state,
                                                                        int playerFacing) const {
    (void) level;
    (void) playerFacing;
    if (DoubleBlock::isUpperHalf(state))
        return {};

    Tag states = state.mStates;
    states.putByte(STATE_UPPER, 1);
    return {BlockPlacementEntry{Vector3i(position.x, position.y + 1, position.z), BlockState(state.mName, states)}};
}

std::vector<Vector3i> SmallDripleafBlock::getAffectedBlocks(Level &level, const Vector3i &position,
                                                            const BlockState &state) const {
    return DoubleBlock::otherHalf(level, position, state);
}

// shears only: Silk Touch does not keep it
bool SmallDripleafBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                  std::vector<BlockDrop> &drops) const {
    (void) fortuneLevel;
    if (isShears(tool))
        drops.push_back({state.mName, 1});
    return true;
}

// the upper half passes the bone meal down; the lower half becomes the bottom of a big dripleaf
bool SmallDripleafBlock::onFertilized(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state) const {
    return fertilize(owner, level, position, state, nullptr);
}

bool SmallDripleafBlock::fertilize(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state, ServerPlayer *player) const {
    if (DoubleBlock::isUpperHalf(state)) {
        const Vector3i lower(position.x, position.y - 1, position.z);
        const BlockState *below = level.peekBlockPtr(lower.x, lower.y, lower.z);
        const Block *block = below == nullptr ? nullptr : VanillaBlocks::fromState(*below);
        if (const auto *small = dynamic_cast<const SmallDripleafBlock *>(block))
            return small->fertilize(owner, level, lower, *below, player);
        return block != nullptr && block->onFertilized(owner, level, lower, *below);
    }

    const Vector3i upper(position.x, position.y + 1, position.z);
    const BlockState *above = level.peekBlockPtr(upper.x, upper.y, upper.z);
    const bool hasUpper = above != nullptr && above->mName == BlockNames::SMALL_DRIPLEAF_BLOCK;
    return BigDripleafBlock::growFromSmall(owner, level, position, state.mStates.getString(STATE_DIRECTION, "south"),
                                           hasUpper ? &upper : nullptr, player);
}

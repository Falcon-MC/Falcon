#include "World/Level/Block/ShearableVegetationBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(ShearableVegetationBlock, 335);

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"

bool ShearableVegetationBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:hanging_roots" || identifier == "minecraft:pale_hanging_moss";
}

bool ShearableVegetationBlock::getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                                        std::vector<BlockDrop> &drops) const {
    (void) fortuneLevel;

    if (isShears(tool) || hasSilkTouch(tool))
        drops.push_back({state.mName, 1});
    return true;
}

// both hang from the block above, the moss from more of itself too
bool ShearableVegetationBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    const Vector3i above = PlacementOrientation::relativePosition(position, PlacementOrientation::FACE_UP);
    return (state.mName == BlockNames::PALE_HANGING_MOSS && BlockQuery::stateAt(level, above).mName == state.mName)
           || BlockSupport::isHeldFrom(level, position, PlacementOrientation::FACE_UP);
}

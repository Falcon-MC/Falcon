#include "World/Level/Block/ShearableVegetationBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(ShearableVegetationBlock, 335);

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"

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

bool ShearableVegetationBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                              const BlockState &state, ServerPlayer *player, bool rapid) const {
    using namespace PlacementOrientation;
    (void) owner;
    (void) rapid;
    if (state.mName != BlockNames::PALE_HANGING_MOSS)
        return false;

    Vector3i tip = position;
    Vector3i next = relativePosition(tip, FACE_DOWN);
    while (BlockQuery::stateAt(level, next).mName == state.mName) {
        tip = next;
        next = relativePosition(tip, FACE_DOWN);
    }
    if (!BlockQuery::isInRange(level, next) || !BlockQuery::isAirAt(level, next)
        || !BlockChangeSystem::change(level, next, DecorationSupport::withState(state, "tip", 1),
                                      BlockChangeCause::Grow, true, player))
        return false;
    level.setBlock(tip, DecorationSupport::withState(state, "tip", 0), false);
    return true;
}

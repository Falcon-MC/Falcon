#include "World/Level/Block/WaterlilyBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(WaterlilyBlock, 334);

namespace {
    // still water, in a plant or a slab too, or ice that melts: packed and blue ice hold no lily pad
    bool canRestAt(Level &level, const Vector3i &position) {
        const LiquidInfo liquid = level.getLiquidInfo(position.x, position.y - 1, position.z);
        if (liquid.water)
            return liquid.source;

        const Vector3i below = PlacementOrientation::relativePosition(position, PlacementOrientation::FACE_DOWN);
        const Block *support = VanillaBlocks::fromIdentifier(BlockQuery::stateAt(level, below).mName);
        return support != nullptr && support->isIceMaterial();
    }
}

bool WaterlilyBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::WATERLILY;
}

// the item clicks the water itself: the pad goes against the clicked face, never in place of the clicked block
Vector3i WaterlilyBlock::resolvePlacementPosition(Level &level, const Vector3i &position, int blockFace) const {
    const BlockState state = BlockQuery::stateAt(level, position);
    if (state.mName == BlockNames::AIR || !BlockSupport::isReplaceable(state))
        return position;
    return PlacementOrientation::relativePosition(position, blockFace);
}

bool WaterlilyBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    return BlockQuery::isAirAt(level, position) && canRestAt(level, position);
}

bool WaterlilyBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return canRestAt(level, position);
}

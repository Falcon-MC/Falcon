#include "World/Level/Block/SporeBlossomBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"

FALCON_REGISTER_BLOCK(SporeBlossomBlock, 328);

bool SporeBlossomBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::SPORE_BLOSSOM;
}

bool SporeBlossomBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    return BlockSupport::isHeldFrom(level, position, PlacementOrientation::FACE_UP);
}

bool SporeBlossomBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return BlockSupport::isHeldFrom(level, position, PlacementOrientation::FACE_UP);
}

#include "World/Level/Block/TripwireHookBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(TripwireHookBlock, 191);

namespace {
    // the side it points to, by direction: south, west, north, east
    constexpr int FACES[] = {PlacementOrientation::FACE_SOUTH, PlacementOrientation::FACE_WEST,
                             PlacementOrientation::FACE_NORTH, PlacementOrientation::FACE_EAST};
}

bool TripwireHookBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:tripwire_hook";
}

bool TripwireHookBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    const int face = FACES[state.mStates.getInt("direction", 0) & 3];
    const Vector3i at = BlockSupport::supportOf(position, face);
    const BlockState *support = level.peekBlockPtr(at.x, at.y, at.z);
    return support == nullptr || BlockSupport::isAttachable(*support, face);
}

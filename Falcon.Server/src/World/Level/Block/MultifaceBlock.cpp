#include "World/Level/Block/MultifaceBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"

FALCON_REGISTER_BLOCK(MultifaceBlock, 329);

#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <optional>

namespace {
    const char *const STATE_FACES = "multi_face_direction_bits";

    const int LOSING_ORDER[] = {PlacementOrientation::FACE_EAST, PlacementOrientation::FACE_WEST,
                                PlacementOrientation::FACE_SOUTH, PlacementOrientation::FACE_NORTH,
                                PlacementOrientation::FACE_DOWN, PlacementOrientation::FACE_UP};

    // the block toward direction offers a full face; nullopt when its chunk is not loaded
    std::optional<bool> holdsToward(Level &level, const Vector3i &position, int direction) {
        const Vector3i support = PlacementOrientation::relativePosition(position, direction);
        const BlockState *state = level.peekBlockPtr(support.x, support.y, support.z);
        if (state == nullptr)
            return std::nullopt;
        return PlacementHelpers::hasSolidFace(*state, direction ^ 1);
    }
}

bool MultifaceBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::SCULK_VEIN || identifier == BlockNames::RESIN_CLUMP;
}

// the face the block clings to has to be a full face, like when a vein spreads
bool MultifaceBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    if (blockFace < 0 || blockFace > 5)
        return false;
    return holdsToward(level, position, blockFace ^ 1).value_or(false);
}

bool MultifaceBlock::watchesNeighbour(const Vector3i &position, const BlockState &state,
                                      const Vector3i *changed) const {
    (void) position;
    (void) state;
    return changed != nullptr;
}

// the game strips one face whose support is gone at each change, and the block with its last one
void MultifaceBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state) const {
    (void) owner;

    const int bits = state.mStates.getInt(STATE_FACES, 0);
    int kept = bits;
    for (const int face: LOSING_ORDER) {
        const int bit = PlacementOrientation::multiFaceBit(face);
        // an unloaded neighbour is unknown: keep the face
        if ((bits & bit) != 0 && !holdsToward(level, position, face).value_or(true)) {
            kept &= ~bit;
            break;
        }
    }

    // with no face at all it goes at the first change
    if (kept == bits && bits != 0)
        return;
    // only its neighbours hear of it: told too, the block would lose the next face at once
    if (kept == 0) {
        level.setBlock(position, VanillaBlocks::AIR().toBlockState(), false);
    } else {
        Tag states = state.mStates;
        states.putInt(STATE_FACES, kept);
        level.setBlock(position, BlockState(state.mName, states), false);
    }
    level.updateAround(position);
}

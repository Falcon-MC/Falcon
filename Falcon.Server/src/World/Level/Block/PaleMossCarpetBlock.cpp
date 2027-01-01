#include "World/Level/Block/PaleMossCarpetBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Vibration/VibrationProperties.h"

FALCON_REGISTER_BLOCK(PaleMossCarpetBlock, 379);

namespace {
    struct Side {
        const char *mState;
        int mFace;
    };

    constexpr Side SIDES[] = {{"pale_moss_carpet_side_north", PlacementOrientation::FACE_NORTH},
                              {"pale_moss_carpet_side_south", PlacementOrientation::FACE_SOUTH},
                              {"pale_moss_carpet_side_west", PlacementOrientation::FACE_WEST},
                              {"pale_moss_carpet_side_east", PlacementOrientation::FACE_EAST}};
    const char *const UPPER = "upper_block_bit";
}

bool PaleMossCarpetBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::PALE_MOSS_CARPET;
}

bool PaleMossCarpetBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    (void) blockFace;
    return !DecorationSupport::isAir(PlacementHelpers::belowOf(level, position));
}

bool PaleMossCarpetBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return canPlaceAt(level, position, PlacementOrientation::FACE_UP);
}

void PaleMossCarpetBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                             const BlockState &state) const {
    if (!canSurvive(level, position, state) || state.mStates.getBool(UPPER, false)) {
        Block::onNeighbourChanged(owner, level, position, state);
        return;
    }

    const BlockState *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    const bool climbs = above != nullptr && matches(above->mName) && above->mStates.getBool(UPPER, false);
    Tag states = state.mStates;
    for (const Side &side: SIDES) {
        const Vector3i at = PlacementOrientation::relativePosition(position, side.mFace);
        const BlockState *wall = level.peekBlockPtr(at.x, at.y, at.z);
        if (wall == nullptr)
            continue;
        const char *height = !BlockShape::isFullCube(*wall)                                         ? "none"
                             : climbs && above->mStates.getString(side.mState, "none") != "none"  ? "tall"
                                                                                                    : "short";
        states.putString(side.mState, height);
    }
    const BlockState climbed(state.mName, states);
    if (!(climbed == state))
        level.setBlock(position, climbed, true);
}

// dampen only, as the other carpets
uint8_t PaleMossCarpetBlock::getVibrationProperties() const {
    return VibrationProperties::DAMPENS;
}

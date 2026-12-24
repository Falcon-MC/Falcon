#include "World/Level/Block/VineBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(VineBlock, 316);

using namespace PlantGrowthHelpers;

namespace {
    const char *VINE_BITS = "vine_direction_bits";

    const int32_t VINE_SPREAD_LIMIT = 5;
    const int32_t VINE_SPREAD_RADIUS = 4;

    bool isSolidAt(Level &level, const Vector3i &position) {
        return level.isSolidAt(position.x, position.y, position.z);
    }

    int32_t rotateClockwise(int32_t face) {
        switch (face) {
            case FACE_NORTH:
                return FACE_EAST;
            case FACE_EAST:
                return FACE_SOUTH;
            case FACE_SOUTH:
                return FACE_WEST;
            default:
                return FACE_NORTH;
        }
    }

    int32_t rotateCounterClockwise(int32_t face) {
        switch (face) {
            case FACE_NORTH:
                return FACE_WEST;
            case FACE_WEST:
                return FACE_SOUTH;
            case FACE_SOUTH:
                return FACE_EAST;
            default:
                return FACE_NORTH;
        }
    }

    int32_t vineBit(int32_t face) {
        switch (face) {
            case FACE_WEST:
                return 0x02;
            case FACE_NORTH:
                return 0x04;
            case FACE_EAST:
                return 0x08;
            default:
                return 0x01;
        }
    }

    bool isHorizontal(int32_t face) {
        return face >= FACE_NORTH;
    }

    bool randomBoolean() {
        return RandomTickSystem::nextInt(2) == 0;
    }
}

bool VineBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:vine";
}

bool VineBlock::canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
    if (blockFace < FACE_DOWN || blockFace == FACE_UP || blockFace > FACE_EAST)
        return false;

    // the game adds no second face by hand: only growth puts several on one vine
    const BlockState *present = level.peekBlockPtr(position.x, position.y, position.z);
    if (present != nullptr && matches(present->mName))
        return false;

    const Vector3i support = side(position, opposite(blockFace));
    const BlockState *block = level.peekBlockPtr(support.x, support.y, support.z);
    return block != nullptr && PlacementHelpers::hasSolidFace(*block, blockFace);
}

BlockState VineBlock::applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const {
    const int32_t bits = context.mFace >= FACE_NORTH && context.mFace <= FACE_EAST
                                 ? vineBit(opposite(context.mFace))
                                 : 0;
    return DecorationSupport::withState(state, VINE_BITS, bits);
}

void VineBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
    (void) owner;
    const Vector3i top = above(position);
    const BlockState *upper = isInRange(level, top) ? level.peekBlockPtr(top.x, top.y, top.z) : nullptr;
    const bool ceiling = upper != nullptr && PlacementHelpers::hasSolidFace(*upper, FACE_DOWN);
    const int32_t inherited = upper != nullptr && matches(upper->mName) ? upper->mStates.getInt(VINE_BITS, 0) : 0;
    const int32_t bits = state.mStates.getInt(VINE_BITS, 0);
    int32_t kept = bits;
    for (int32_t face: HORIZONTAL_FACES) {
        const int32_t bit = vineBit(face);
        if ((bits & bit) == 0 || (inherited & bit) != 0)
            continue;

        const Vector3i support = side(position, face);
        const BlockState *wall = level.peekBlockPtr(support.x, support.y, support.z);
        if (wall != nullptr && !PlacementHelpers::hasSolidFace(*wall, opposite(face)))
            kept &= ~bit;
    }

    if (kept == 0 && !ceiling)
        level.setBlock(position, VanillaBlocks::AIR().toBlockState(), true);
    else if (kept != bits)
        level.setBlock(position, DecorationSupport::withState(state, VINE_BITS, kept), true);
}

void VineBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state) const {
    (void) owner;

    if (RandomTickSystem::nextInt(4) != 0)
        return;

    const int32_t face = RandomTickSystem::nextInt(6);
    const Vector3i target = side(position, face);
    int32_t bits = state.mStates.getInt(VINE_BITS, 0);

    if (face == FACE_UP && isInRange(level, target) && isAirAt(level, target)) {
        if (!canSpread(level, position))
            return;

        for (int32_t horizontal: HORIZONTAL_FACES) {
            if (randomBoolean() || !isSolidAt(level, above(side(position, horizontal))))
                bits &= ~vineBit(horizontal);
        }
        putVineOnHorizontalFace(level, position, target, bits);
        return;
    }

    if (isHorizontal(face) && (bits & vineBit(face)) != vineBit(face)) {
        if (!canSpread(level, position))
            return;

        const BlockState targetState = stateAt(level, target);
        if (!DecorationSupport::isAir(targetState)) {
            if (!DecorationSupport::isTransparent(targetState))
                putVine(level, position, position, bits | vineBit(face));
            return;
        }

        const int32_t clockwise = rotateClockwise(face);
        const int32_t counterClockwise = rotateCounterClockwise(face);
        const Vector3i clockwiseTarget = side(target, clockwise);
        const Vector3i counterClockwiseTarget = side(target, counterClockwise);
        const bool onClockwise = (bits & vineBit(clockwise)) == vineBit(clockwise);
        const bool onCounterClockwise = (bits & vineBit(counterClockwise)) == vineBit(counterClockwise);

        if (onClockwise && isSolidAt(level, clockwiseTarget))
            putVine(level, position, target, vineBit(clockwise));
        else if (onCounterClockwise && isSolidAt(level, counterClockwiseTarget))
            putVine(level, position, target, vineBit(counterClockwise));
        else if (onClockwise && isAirAt(level, clockwiseTarget) && isSolidAt(level, side(position, clockwise)))
            putVine(level, position, clockwiseTarget, vineBit(opposite(face)));
        else if (onCounterClockwise && isAirAt(level, counterClockwiseTarget)
                 && isSolidAt(level, side(position, counterClockwise)))
            putVine(level, position, counterClockwiseTarget, vineBit(opposite(face)));
        else if (isSolidAt(level, above(target)))
            putVine(level, position, target, 0);
        return;
    }

    const Vector3i under = below(position);
    if (!isInRange(level, under))
        return;

    const BlockState underState = stateAt(level, under);
    const bool underIsVine = matches(underState.mName);
    if (!underIsVine && !DecorationSupport::isAir(underState))
        return;

    for (int32_t horizontal: HORIZONTAL_FACES) {
        if (randomBoolean())
            bits &= ~vineBit(horizontal);
    }

    const int32_t underBits = underIsVine ? underState.mStates.getInt(VINE_BITS, 0) : 0;
    putVineOnHorizontalFace(level, position, under, underBits | bits);
}

bool VineBlock::canSpread(Level &level, const Vector3i &position) {
    int32_t count = 0;
    for (int32_t x = position.x - VINE_SPREAD_RADIUS; x <= position.x + VINE_SPREAD_RADIUS; ++x) {
        for (int32_t z = position.z - VINE_SPREAD_RADIUS; z <= position.z + VINE_SPREAD_RADIUS; ++z) {
            for (int32_t y = position.y - 1; y <= position.y + 1; ++y) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state != nullptr && matches(state->mName) && ++count >= VINE_SPREAD_LIMIT)
                    return false;
            }
        }
    }
    return true;
}

void VineBlock::putVine(Level &level, const Vector3i &source, const Vector3i &position, int32_t bits) {
    const BlockState existing = stateAt(level, position);
    if (matches(existing.mName) && existing.mStates.getInt(VINE_BITS, 0) == bits)
        return;

    BlockChangeSystem::spread(level, source, position,
                              DecorationSupport::withState(VanillaBlocks::VINE().toBlockState(), VINE_BITS, bits),
                              true);
}

void VineBlock::putVineOnHorizontalFace(Level &level, const Vector3i &source, const Vector3i &position, int32_t bits) {
    for (int32_t horizontal: HORIZONTAL_FACES) {
        if ((bits & vineBit(horizontal)) == vineBit(horizontal)) {
            putVine(level, source, position, bits);
            return;
        }
    }
}

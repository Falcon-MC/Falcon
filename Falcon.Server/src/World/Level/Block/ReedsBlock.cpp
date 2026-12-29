#include "World/Level/Block/ReedsBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/LevelGen/Feature/IFeature.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(ReedsBlock, 312);

using namespace PlantGrowthHelpers;

namespace {
    const int32_t MAX_REEDS_HEIGHT = 3;

    bool hasSupport(Level &level, const Vector3i &position, bool allowUnloaded) {
        const Vector3i soil = below(position);
        const BlockState ground = stateAt(level, soil);
        if (DecorationSupport::reedsSupportValid(level, ground, soil.x, soil.y, soil.z))
            return true;
        if (!IFeature::isSupportDirt(ground) && !DecorationSupport::isSand(ground))
            return false;

        for (const int32_t face: HORIZONTAL_FACES) {
            const Vector3i neighbour = side(soil, face);
            const BlockState *water = level.peekBlockPtr(neighbour.x, neighbour.y, neighbour.z, 1);
            // a source across the chunk boundary may not have loaded yet
            if (water == nullptr ? allowUnloaded : DecorationSupport::isWater(*water))
                return true;
        }
        return false;
    }
}

bool ReedsBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:reeds";
}

bool ReedsBlock::canPlaceAt(Level &level, const Vector3i &position, int face) const {
    (void) face;
    return hasSupport(level, position, false);
}

bool ReedsBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return hasSupport(level, position, true);
}

void ReedsBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) const {
    if (!hasSupport(level, position, false)) {
        onNeighbourChanged(owner, level, position, state);
        return;
    }

    const Vector3i top = above(position);
    if (!isInRange(level, top) || !isAirAt(level, top))
        return;

    int32_t height = 0;
    Vector3i current = position;
    while (height < MAX_REEDS_HEIGHT && matches(stateAt(level, current).mName)) {
        ++height;
        current = below(current);
    }

    if (height >= MAX_REEDS_HEIGHT)
        return;

    const int32_t age = state.mStates.getInt(AGE, 0);
    if (age < MAX_AGE) {
        level.setBlock(position, DecorationSupport::withState(state, AGE, age + 1), false);
        return;
    }

    if (BlockChangeSystem::change(level, top, VanillaBlocks::REEDS().toBlockState(), BlockChangeCause::Grow, true))
        resetAge(level, position, state);
}

bool ReedsBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;

    Vector3i foot = position;
    while (matches(stateAt(level, below(foot)).mName))
        foot = below(foot);

    bool grown = false;
    for (int32_t height = 1; height < MAX_REEDS_HEIGHT; ++height) {
        const Vector3i at(foot.x, foot.y + height, foot.z);
        if (matches(stateAt(level, at).mName))
            continue;
        if (!isInRange(level, at) || !isAirAt(level, at)
            || !BlockChangeSystem::change(level, at, VanillaBlocks::REEDS().toBlockState(), BlockChangeCause::Grow,
                                          true, player))
            break;
        grown = true;
    }
    return grown;
}

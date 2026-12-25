#include "World/Level/Block/FlowerBedBlock.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlacementHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"

#include <algorithm>

FALCON_REGISTER_BLOCK(FlowerBedBlock, 316);

namespace {
    // one less than the flowers in the block
    const char *const GROWTH = "growth";
    const int32_t MAX_GROWTH = 3;
}

bool FlowerBedBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {"minecraft:pink_petals", "minecraft:wildflowers", "minecraft:leaf_litter"});
}

bool FlowerBedBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) rapid;
    if (state.mName == BlockNames::LEAF_LITTER)
        return false;

    const int32_t growth = state.mStates.getInt(GROWTH, 0);
    if (growth < MAX_GROWTH)
        return BlockChangeSystem::change(level, position, DecorationSupport::withState(state, GROWTH, growth + 1),
                                         BlockChangeCause::Grow, true, player);

    owner.dropItem(level, VectorMath::centerOf(position), owner.createItemStack(state.mName, 1),
                   ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
    return true;
}

PlacementMergeResult FlowerBedBlock::mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                                    const Vector3f &clickPosition, Vector3i &position,
                                                    BlockState &state) const {
    (void) blockFace;
    (void) clickPosition;
    return PlacementHelpers::addOneMore(level, clickedPosition, getIdentifier(), GROWTH, MAX_GROWTH, position, state);
}

int32_t FlowerBedBlock::getResourceCount(const BlockState &state) const {
    return std::clamp(state.mStates.getInt(GROWTH, 0), 0, MAX_GROWTH) + 1;
}

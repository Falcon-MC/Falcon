#include "World/Level/Block/PropaguleBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(PropaguleBlock, 327);

namespace {
    const char *const HANGING = "hanging";
    const char *const STAGE = "propagule_stage";
    const int32_t RIPE_STAGE = 4;
    const float TREE_CHANCE = 0.45f;
    const int32_t TICKS_PER_TREE = 7;

    bool isHanging(const BlockState &state) {
        return state.mStates.getByte(HANGING, 0) != 0;
    }

    bool ripen(Level &level, const Vector3i &position, const BlockState &state, ServerPlayer *player) {
        const int32_t stage = state.mStates.getInt(STAGE, 0);
        return stage < RIPE_STAGE
               && BlockChangeSystem::change(level, position, DecorationSupport::withState(state, STAGE, stage + 1),
                                            BlockChangeCause::Grow, true, player);
    }

    bool growTree(Level &level, const Vector3i &position, ServerPlayer *player) {
        const bool tall = RandomTickSystem::nextFloat() < 0.85f;
        const bool nest = RandomTickSystem::nextFloat() < 0.01f;
        const char *const feature = tall ? (nest ? "minecraft:tall_mangrove_tree_with_beenest_feature"
                                                 : "minecraft:tall_mangrove_tree_feature")
                                         : (nest ? "minecraft:mangrove_tree_with_beenest_feature"
                                                 : "minecraft:mangrove_tree_feature");
        return PlantFeature::grow(level, position, player, [&](BlockManager &blocks, std::mt19937 &random) {
            blocks.setBlockStateAt(position.x, position.y, position.z, BlockState(BlockNames::AIR));
            OverworldRulePlacer::placeFeature(blocks, feature, position.x, position.y, position.z, random);
        });
    }
}

bool PropaguleBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:mangrove_propagule";
}

BlockState PropaguleBlock::applyPlacementOrientation(const BlockState &state,
                                                     const BlockPlacementContext &context) const {
    (void) context;
    Tag states = state.mStates;
    states.putByte(HANGING, 0);
    return BlockState(state.mName, states);
}

bool PropaguleBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    if (!isHanging(state))
        return PlantBlock::canSurvive(level, position, state);

    const BlockState *above = level.peekBlockPtr(position.x, position.y + 1, position.z);
    return above == nullptr || above->mName == BlockNames::MANGROVE_LEAVES;
}

void PropaguleBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state) const {
    (void) owner;
    if (isHanging(state))
        ripen(level, position, state, nullptr);
    else if (RandomTickSystem::nextInt(TICKS_PER_TREE) == 0)
        growTree(level, position, nullptr);
}

bool PropaguleBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    if (isHanging(state))
        return ripen(level, position, state, player);
    // a failed try is used up too, as on a sapling
    return !PlantFeature::takes(TREE_CHANCE, player, rapid) || growTree(level, position, player);
}

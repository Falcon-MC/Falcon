#include "World/Level/Block/ShortGrassBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/VanillaBlocks.h"

FALCON_REGISTER_BLOCK(ShortGrassBlock, 319);

bool ShortGrassBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:short_grass", "minecraft:fern"});
}

bool ShortGrassBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &state, ServerPlayer *player, bool rapid) const {
    using namespace PlantGrowthHelpers;
    (void) owner;
    (void) rapid;

    const Vector3i top = above(position);
    if (!isInRange(level, top) || !isAirAt(level, top) || !canSurvive(level, position, state))
        return false;

    BlockState lower = (state.mName == BlockNames::SHORT_GRASS ? VanillaBlocks::TALL_GRASS()
                                                               : VanillaBlocks::LARGE_FERN()).toBlockState();
    lower.mStates.putByte("upper_block_bit", 0);
    BlockState upper = lower;
    upper.mStates.putByte("upper_block_bit", 1);
    BlockChangeSystem::StructureBlocks blocks{{position, lower}, {top, upper}};
    if (!BlockChangeSystem::allows(level, position, lower, BlockChangeCause::Grow, nullptr, player)
        || !BlockChangeSystem::prepareStructure(level, position, blocks, player))
        return false;
    BlockChangeSystem::applyStructure(level, blocks, false);
    return true;
}

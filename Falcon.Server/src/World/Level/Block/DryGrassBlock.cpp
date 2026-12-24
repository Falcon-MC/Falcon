#include "World/Level/Block/DryGrassBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/VanillaBlocks.h"

FALCON_REGISTER_BLOCK(DryGrassBlock, 324);

bool DryGrassBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:short_dry_grass", "minecraft:tall_dry_grass"});
}

bool DryGrassBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) rapid;
    if (state.mName == BlockNames::SHORT_DRY_GRASS)
        return BlockChangeSystem::change(level, position, VanillaBlocks::TALL_DRY_GRASS().toBlockState(),
                                         BlockChangeCause::Grow, true, player);

    const Block *shortGrass = VanillaBlocks::fromIdentifier(BlockNames::SHORT_DRY_GRASS);
    return shortGrass != nullptr && PlantGrowthHelpers::spreadBeside(level, position, *shortGrass, false, player);
}

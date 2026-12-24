#include "World/Level/Block/FlowerBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(FlowerBlock, 318);

bool FlowerBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {"minecraft:dandelion", "minecraft:poppy", "minecraft:blue_orchid",
                                       "minecraft:allium", "minecraft:azure_bluet", "minecraft:red_tulip",
                                       "minecraft:orange_tulip", "minecraft:white_tulip", "minecraft:pink_tulip",
                                       "minecraft:oxeye_daisy", "minecraft:cornflower",
                                       "minecraft:lily_of_the_valley", "minecraft:open_eyeblossom",
                                       "minecraft:closed_eyeblossom"});
}

// 48 walks of one to three steps over the grass around, a flower at the end of each that stops in the air. One poppy or
// dandelion in 8 comes out as the other
bool FlowerBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, ServerPlayer *player, bool rapid) const {
    using namespace PlantGrowthHelpers;
    (void) owner;
    (void) rapid;

    bool grown = false;
    for (int32_t walk = 16; walk < 64; ++walk) {
        Vector3i at = above(position);
        bool open = true;
        for (int32_t step = walk / 16; open && step > 0; --step) {
            at.x += RandomTickSystem::nextInt(3) - 1;
            at.y += (RandomTickSystem::nextInt(3) - 1) * RandomTickSystem::nextInt(3) / 2;
            at.z += RandomTickSystem::nextInt(3) - 1;
            const BlockState *ground = level.peekBlockPtr(at.x, at.y - 1, at.z);
            const BlockState *here = level.peekBlockPtr(at.x, at.y, at.z);
            open = ground != nullptr && here != nullptr && ground->mName == BlockNames::GRASS_BLOCK
                   && !BlockSupport::isSolid(*here);
        }
        if (!open || !isInRange(level, at) || !isAirAt(level, at))
            continue;

        const bool poppy = state.mName == BlockNames::POPPY;
        const bool changes = (poppy || state.mName == BlockNames::DANDELION) && RandomTickSystem::nextInt(8) == 0;
        const BlockState flower = !changes ? toBlockState()
                                  : poppy  ? VanillaBlocks::DANDELION().toBlockState()
                                           : VanillaBlocks::POPPY().toBlockState();
        grown = BlockChangeSystem::change(level, at, flower, BlockChangeCause::Grow, false, player) || grown;
    }
    return grown;
}

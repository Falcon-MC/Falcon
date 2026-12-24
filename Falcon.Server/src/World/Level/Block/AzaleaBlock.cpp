#include "World/Level/Block/AzaleaBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Tree/AzaleaTree.h"
#include "World/Level/LevelGen/Random/SimpleRandom.h"

FALCON_REGISTER_BLOCK(AzaleaBlock, 326);

namespace {
    const float TREE_CHANCE = 0.45f;
}

bool AzaleaBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:azalea", "minecraft:flowering_azalea"});
}

bool AzaleaBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    // a failed try is used up too, as on a sapling
    if (!PlantFeature::takes(TREE_CHANCE, player, rapid))
        return true;

    return PlantFeature::grow(level, position, player, [&](BlockManager &blocks, std::mt19937 &random) {
        blocks.setBlockStateAt(position.x, position.y, position.z, BlockState(BlockNames::AIR));
        SimpleRandom source((int64_t) random());
        AzaleaTree().generate(blocks, source, position.x, position.y, position.z);
    });
}

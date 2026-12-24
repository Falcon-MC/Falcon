#include "World/Level/Block/NetherPlantBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/LevelGen/Nether/Feature/NetherFeatures.h"

FALCON_REGISTER_BLOCK(NetherPlantBlock, 325);

namespace {
    const float HUGE_CHANCE = 0.4f;
}

bool NetherPlantBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {"minecraft:crimson_fungus", "minecraft:warped_fungus", "minecraft:crimson_roots",
                                       "minecraft:warped_roots", "minecraft:nether_sprouts"});
}

bool NetherPlantBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    const bool crimson = state.mName == BlockNames::CRIMSON_FUNGUS;
    if (!crimson && state.mName != BlockNames::WARPED_FUNGUS)
        return false;

    const std::string ground = BlockQuery::stateAt(level, Vector3i(position.x, position.y - 1, position.z)).mName;
    if (ground != (crimson ? BlockNames::CRIMSON_NYLIUM : BlockNames::WARPED_NYLIUM))
        return false;
    // a failed try is used up too, unlike on a mushroom
    if (!PlantFeature::takes(HUGE_CHANCE, player, rapid))
        return true;

    return PlantFeature::grow(level, position, player, [&](BlockManager &blocks, std::mt19937 &random) {
        if (crimson)
            NetherFeatures::placeHugeCrimsonFungus(blocks, position.x, position.y, position.z, random);
        else
            NetherFeatures::placeHugeWarpedFungus(blocks, position.x, position.y, position.z, random);
    });
}

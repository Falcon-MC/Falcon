#include "World/Level/Block/MushroomBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"

FALCON_REGISTER_BLOCK(MushroomBlock, 319);

namespace {
    const float HUGE_CHANCE = 0.4f;
}

bool MushroomBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:brown_mushroom", "minecraft:red_mushroom"});
}

bool MushroomBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    if (!PlantFeature::takes(HUGE_CHANCE, player, rapid))
        return false;

    const char *const feature = state.mName == BlockNames::BROWN_MUSHROOM ? "minecraft:huge_brown_mushroom_feature"
                                                                          : "minecraft:huge_red_mushroom_feature";
    return PlantFeature::grow(level, position, player, [&](BlockManager &blocks, std::mt19937 &random) {
        OverworldRulePlacer::placeFeature(blocks, feature, position.x, position.y, position.z, random);
    });
}

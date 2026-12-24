#include "World/Level/Block/MossBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/PlantFeature.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"

FALCON_REGISTER_BLOCK(MossBlock, 327);

bool MossBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:moss_block", "minecraft:pale_moss_block"});
}

bool MossBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) rapid;
    const Vector3i top(position.x, position.y + 1, position.z);
    if (!BlockQuery::isInRange(level, top) || !BlockQuery::isAirAt(level, top))
        return false;

    const char *const feature = state.mName == BlockNames::MOSS_BLOCK ? "minecraft:moss_patch_bonemeal_feature"
                                                                      : "minecraft:pale_moss_patch_bonemeal_feature";
    return PlantFeature::grow(level, top, player, [&](BlockManager &blocks, std::mt19937 &random) {
        OverworldRulePlacer::placeFeature(blocks, feature, top.x, top.y, top.z, random);
    });
}

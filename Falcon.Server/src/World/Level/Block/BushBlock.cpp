#include "World/Level/Block/BushBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/PlantGrowthHelpers.h"

FALCON_REGISTER_BLOCK(BushBlock, 323);

bool BushBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:bush", "minecraft:firefly_bush"});
}

bool BushBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;
    return PlantGrowthHelpers::spreadBeside(level, position, *this, true, player);
}

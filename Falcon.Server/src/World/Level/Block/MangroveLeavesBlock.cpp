#include "World/Level/Block/MangroveLeavesBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/VanillaBlocks.h"

FALCON_REGISTER_BLOCK(MangroveLeavesBlock, 289);

bool MangroveLeavesBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:mangrove_leaves";
}

bool MangroveLeavesBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                         const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;
    const Vector3i under(position.x, position.y - 1, position.z);
    BlockState propagule = VanillaBlocks::MANGROVE_PROPAGULE().toBlockState();
    propagule.mStates.putByte("hanging", 1);
    return BlockQuery::isInRange(level, under) && BlockQuery::isAirAt(level, under)
           && BlockChangeSystem::change(level, under, propagule, BlockChangeCause::Grow, true, player);
}

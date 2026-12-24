#include "World/Level/Block/RootedDirtBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/VanillaBlocks.h"

FALCON_REGISTER_BLOCK(RootedDirtBlock, 329);

bool RootedDirtBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:dirt_with_roots";
}

bool RootedDirtBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    (void) state;
    (void) rapid;
    const Vector3i under(position.x, position.y - 1, position.z);
    return BlockQuery::isInRange(level, under) && BlockQuery::isAirAt(level, under)
           && BlockChangeSystem::change(level, under, VanillaBlocks::HANGING_ROOTS().toBlockState(),
                                        BlockChangeCause::Grow, true, player);
}

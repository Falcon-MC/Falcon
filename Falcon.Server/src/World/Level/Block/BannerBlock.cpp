#include "World/Level/Block/BannerBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/Actor/BannerBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/OrientationHelpers.h"

FALCON_REGISTER_BLOCK(BannerBlock, 200);

bool BannerBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:standing_banner";
}

BlockState BannerBlock::applyPlacementOrientation(const BlockState &state,
                                                  const BlockPlacementContext &context) const {
    const Tag *defaults = context.mFace < PlacementOrientation::FACE_NORTH
                                  ? nullptr
                                  : BlockPaletteRegistry::getInstance().getDefaultStates(BlockNames::WALL_BANNER);
    if (defaults == nullptr)
        return Block::applyPlacementOrientation(state, context);

    Tag states = *defaults;
    OrientationHelpers::setFacingDirection(states, context.mFace);
    return BlockState(BlockNames::WALL_BANNER, states);
}

bool BannerBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return BlockSupport::isHeldFrom(level, position, PlacementOrientation::FACE_DOWN);
}

void BannerBlock::onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                           const BlockState &state, const ItemStack &usedItem, int blockFace) const {
    (void) blockFace;
    BannerBlockActor::placeFromItem(owner, player, position, state, usedItem);
}

const char *BannerBlock::getBlockActorId() const {
    return BannerBlockActor::BLOCK_ACTOR_ID;
}

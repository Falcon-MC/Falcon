#include "World/Level/Block/IceBlock.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Block/BlockNames.h"

FALCON_REGISTER_BLOCK(IceBlock, 137);

namespace {
    const int MELT_LIGHT_LEVEL = 12;
}

bool IceBlock::matches(const std::string &identifier) {
    return identifier == IDENTIFIER;
}

bool IceBlock::meltsWhenBroken(Level &level, const ServerPlayer &player, const Vector3i &position,
                               const ItemStack &tool) {
    if (player.isCreative() || hasSilkTouch(tool) || level.getDimensionType() == DimensionType::Nether)
        return false;

    const BlockState *below = level.peekBlockPtr(position.x, position.y - 1, position.z);
    if (below == nullptr)
        return false;

    // a pack block has no material here: taken for a solid one
    BlockMaterialType material;
    return !BlockMaterial::find(*below, material)
           || (BlockMaterial::flagsOf(material) & (BlockMaterial::FLAG_SOLID | BlockMaterial::FLAG_LIQUID)) != 0;
}

BlockState IceBlock::getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                          const ItemStack &tool) const {
    return meltsWhenBroken(level, player, position, tool) ? WaterBlock::source() : BlockState();
}

void IceBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const {
    (void) owner;
    (void) state;

    if (RandomTickSystem::getBlockLight(level, position) < MELT_LIGHT_LEVEL)
        return;

    const BlockState melted = level.getDimensionType() == DimensionType::Nether ? BlockState(BlockNames::AIR)
                                                                                : WaterBlock::source();
    BlockChangeSystem::change(level, position, melted, BlockChangeCause::Fade, true);
}

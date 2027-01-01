#include "World/Level/Block/GrassPathBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/DoorBlock.h"
#include "World/Level/Block/FenceGateBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(GrassPathBlock, 246);

bool GrassPathBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:grass_path";
}

// 15/16 high: the client stands players a sixteenth lower than on a full block
bool GrassPathBlock::getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const {
    (void) state;
    (void) actor;
    shape = AxisAlignedBB(0.0f, 0.0f, 0.0f, 1.0f, 0.9375f, 1.0f);
    return true;
}

void GrassPathBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                        const BlockState &state) const {
    (void) owner;
    (void) state;

    const BlockState above = level.getBlockState(position.x, position.y + 1, position.z);
    BlockMaterialType material;
    const bool solid = BlockMaterial::find(above, material)
                               ? (BlockMaterial::flagsOf(material) & BlockMaterial::FLAG_SUPPORTS_CAKE) != 0
                               : Level::isSolid(above);
    // the lower half of a door broke off in the measure without touching the path
    if (!solid || VanillaBlocks::getAs<FenceGateBlock>(above.mName) != nullptr
        || VanillaBlocks::getAs<DoorBlock>(above.mName) != nullptr)
        return;
    level.setBlock(position, BlockState(BlockNames::DIRT), true);
}

#include "World/Level/Block/PistonArmBlock.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(PistonArmBlock, 150);

namespace {
    void breakPiston(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &arm,
                     bool dropItems) {
        const int face = PistonSystem::getPistonFace(arm);
        const Vector3i piston = RedstoneFace::relative(position, RedstoneFace::opposite(face));
        const BlockState state = level.getBlockState(piston.x, piston.y, piston.z);
        if (PistonSystem::isPiston(state.mName) && PistonSystem::getPistonFace(state) == face)
            BlockActionHandler::destroyBlock(owner, level, piston, state, dropItems, ItemStack::air());
    }
}

bool PistonArmBlock::matches(const std::string &identifier) {
    return PistonSystem::isArmCollision(identifier);
}

void PistonArmBlock::onPlayerWillDestroy(ServerNetworkHandler &owner, ServerPlayer &player, Level &level,
                                         const Vector3i &position, const BlockState &state) const {
    // in creative the piston goes without a drop
    if (player.isCreative())
        breakPiston(owner, level, position, state, false);
}

void PistonArmBlock::onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) const {
    breakPiston(owner, level, position, state, true);
}

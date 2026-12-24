#include "World/Actor/Movement/Systems/ClimbOutOfLiquidSystem.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <cmath>

void ClimbOutOfLiquidSystem::tick(PlayerMovementContext &context) {
    if ((!context.waterTravel.active && !context.liquidTravel.lava)
        || (!context.travel.moved.mCollidedX && !context.travel.moved.mCollidedZ))
        return;

    const auto &state = context.state;
    // the game probes from the moved box with post-drag velocity and this input's rise
    const float lift = RISE - (state.simulated.y - state.start.y) + state.velocity.y;
    if (isFree(context.blocks, context.travel.box.offset(state.velocity.x, lift, state.velocity.z), &context.player))
        context.state.velocity.y = SPEED;
}

bool ClimbOutOfLiquidSystem::isFree(const BlockView &blocks, const AxisAlignedBB &probe, const Actor *actor) {
    if (MovementPhysics::collides(blocks, probe, actor))
        return false;
    for (int32_t x = (int32_t) std::floor(probe.mMinX); x < (int32_t) std::ceil(probe.mMaxX); ++x) {
        for (int32_t y = (int32_t) std::floor(probe.mMinY); y < (int32_t) std::ceil(probe.mMaxY); ++y) {
            for (int32_t z = (int32_t) std::floor(probe.mMinZ); z < (int32_t) std::ceil(probe.mMaxZ); ++z) {
                if (blocks.peekBlockPtr(x, y, z) == nullptr)
                    return false;
                const LiquidInfo liquid = blocks.getLiquidInfo(x, y, z);
                if (liquid.water || liquid.lava)
                    return false;
            }
        }
    }
    return true;
}

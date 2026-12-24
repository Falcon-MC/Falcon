#include "World/Actor/Movement/Systems/BubbleColumnMovementSystem.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

using namespace MovementPhysics;

void BubbleColumnMovementSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;

    if (context.abilities.flying)
        return;

    push(context.blocks, boxAt(state.start, context.pose.mHeight, context.pose.mWidth), state.velocity);
}

void BubbleColumnMovementSystem::push(const BlockView &blocks, const AxisAlignedBB &box, Vector3f &velocity) {
    for (int32_t x = (int32_t) std::floor(box.mMinX); x < (int32_t) std::ceil(box.mMaxX); x++) {
        for (int32_t y = (int32_t) std::floor(box.mMinY); y < (int32_t) std::ceil(box.mMaxY); y++) {
            for (int32_t z = (int32_t) std::floor(box.mMinZ); z < (int32_t) std::ceil(box.mMaxZ); z++) {
                const LiquidInfo info = blocks.getLiquidInfo(x, y, z);
                if (!info.bubble)
                    continue;
                const BlockState *above = blocks.peekBlockPtr(x, y + 1, z);
                const bool surface = above == nullptr || above->mName == BlockNames::AIR;
                velocity.y = info.dragDown ? std::max(surface ? -0.9f : -0.3f, velocity.y - 0.03f)
                                           : std::min(surface ? 1.8f : 0.7f, velocity.y + (surface ? 0.1f : 0.06f));
            }
        }
    }
}

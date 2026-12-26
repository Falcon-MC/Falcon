#include "World/Actor/Movement/Systems/PlayerPostTravelSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Protocol/Types/StartGameTypes.h"

#include <cmath>

using namespace MovementPhysics;

namespace MovementPhysics {
    void slideAlongHoney(const BlockView &blocks, const AxisAlignedBB &box, Vector3f &velocity) {
        const AxisAlignedBB contact = box.expand(-BLOCK_CONTACT_TRIM, -BLOCK_CONTACT_TRIM, -BLOCK_CONTACT_TRIM);
        for (int32_t x = (int32_t) std::floor(contact.mMinX); x < (int32_t) std::ceil(contact.mMaxX); x++) {
            for (int32_t y = (int32_t) std::floor(contact.mMinY); y < (int32_t) std::ceil(contact.mMaxY); y++) {
                for (int32_t z = (int32_t) std::floor(contact.mMinZ); z < (int32_t) std::ceil(contact.mMaxZ); z++) {
                    const Block *block = blockAt(blocks, (float) x, (float) y, (float) z);
                    if (block == nullptr || !block->getBehavior().slidesAlongSides())
                        continue;
                    velocity.x *= HONEY_HORIZONTAL_SLIDE;
                    velocity.y = std::max(HONEY_MAX_FALL, velocity.y);
                    velocity.z *= HONEY_HORIZONTAL_SLIDE;
                }
            }
        }
    }
}

void PlayerPostTravelSystem::tick(PlayerMovementContext &context) {
    slowOnBlocks(context);
    context.player.setJumpDelay(context.state.jumpDelay);
}

void PlayerPostTravelSystem::slowOnBlocks(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &abilities = context.abilities;
    auto &travel = context.travel;

    // slime and honey slow the walk after gravity and drag; a fast rise (slime bounce) isn't damped
    if (travel.standsOnSlowingBlock && !context.pose.mSneaking && !context.input.pressingSneak
        && state.velocity.y < WALK_SLOWDOWN_LIMIT) {
        const float slowdown = WALK_SLOWDOWN_BASE + std::fabs(state.velocity.y) * WALK_SLOWDOWN_PER_VELOCITY;
        state.velocity.x *= slowdown;
        state.velocity.z *= slowdown;
    }

    if (!abilities.spectator && !context.waterTravel.active)
        slideAlongHoney(context.blocks, travel.box, state.velocity);
}

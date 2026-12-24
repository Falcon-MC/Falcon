#include "World/Actor/Movement/Systems/PlayerCollisionSystem.h"
#include "World/Actor/Movement/Systems/ClientAcceptanceSystem.h"
#include "World/Actor/Movement/BlockCollisionEngine.h"
#include "World/Actor/Movement/GlidingCollisionDamageSystem.h"
#include "World/Actor/ActorFlags.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/VanillaBlocks.h"
#include <limits>
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Level/Level.h"
#include "Protocol/Types/StartGameTypes.h"

#include <cmath>

using namespace MovementPhysics;

namespace MovementPhysics {
    bool stuckMultiplier(const BlockView &blocks, const Actor &actor, const AxisAlignedBB &box, Vector3f &multiplier) {
        bool stuck = false;
        for (int32_t x = (int32_t) std::floor(box.mMinX); x < (int32_t) std::ceil(box.mMaxX); x++) {
            for (int32_t y = (int32_t) std::floor(box.mMinY); y < (int32_t) std::ceil(box.mMaxY); y++) {
                for (int32_t z = (int32_t) std::floor(box.mMinZ); z < (int32_t) std::ceil(box.mMaxZ); z++) {
                    const Block *block = blockAt(blocks, (float) x, (float) y, (float) z);
                    Vector3f blockMultiplier;
                    if (block == nullptr || !block->getStuckMultiplier(actor, blockMultiplier))
                        continue;
                    if (!stuck) {
                        multiplier = blockMultiplier;
                        stuck = true;
                        continue;
                    }
                    multiplier.x = std::min(multiplier.x, blockMultiplier.x);
                    multiplier.y = std::min(multiplier.y, blockMultiplier.y);
                    multiplier.z = std::min(multiplier.z, blockMultiplier.z);
                }
            }
        }
        return stuck;
    }

    bool findSupportingBlock(const BlockView &blocks, const Actor &actor, const AxisAlignedBB &probe,
                             const Vector3f &feet, Vector3i &found) {
        const float centerX = std::floor(feet.x) + 0.5f;
        const float centerY = std::floor(feet.y) + 0.5f;
        const float centerZ = std::floor(feet.z) + 0.5f;
        float best = std::numeric_limits<float>::max();
        bool any = false;
        for (int32_t x = (int32_t) std::floor(probe.mMinX); x <= (int32_t) std::floor(probe.mMaxX); x++) {
            for (int32_t y = (int32_t) std::floor(probe.mMinY) - 1; y <= (int32_t) std::floor(probe.mMaxY); y++) {
                for (int32_t z = (int32_t) std::floor(probe.mMinZ); z <= (int32_t) std::floor(probe.mMaxZ); z++) {
                    const BlockState *state = blocks.peekBlockPtr(x, y, z);
                    if (state == nullptr)
                        continue;
                    const AxisAlignedBB shape = BlockShape::getShapeAt(*state, x, y, z, &actor);
                    if (shape.mMaxY <= shape.mMinY || !shape.intersectsWith(probe))
                        continue;

                    const float dx = (float) x - centerX;
                    const float dy = (float) y - centerY;
                    const float dz = (float) z - centerZ;
                    const float distance = dx * dx + dy * dy + dz * dz;
                    if (distance < best) {
                        best = distance;
                        found = Vector3i(x, y, z);
                        any = true;
                    }
                }
            }
        }
        return any;
    }

    const BlockBehavior &behaviorAt(const BlockView &blocks, int32_t x, int32_t y, int32_t z) {
        static const BlockBehavior air;
        const BlockState *state = blocks.peekBlockPtr(x, y, z);
        return state == nullptr ? air : Block(*state).getBehavior();
    }

    const BlockBehavior &behaviorUnder(const BlockView &blocks, const Vector3f &feet, const ServerPlayer &player) {
        if (player.hasSupportingBlock()) {
            const Vector3i &support = player.getSupportingBlock();
            return behaviorAt(blocks, support.x, support.y, support.z);
        }

        const int32_t x = (int32_t) std::floor(feet.x);
        const int32_t y = (int32_t) std::floor(feet.y - SUPPORT_PROBE_DEPTH);
        const int32_t z = (int32_t) std::floor(feet.z);
        const BlockState *under = blocks.peekBlockPtr(x, y, z);
        if (under == nullptr || BlockShape::hasCollision(*under, &player))
            return behaviorAt(blocks, x, y, z);

        const int32_t belowY = (int32_t) std::floor(feet.y) - 1;
        const BlockState *below = blocks.peekBlockPtr(x, belowY, z);
        if (below != nullptr && BlockShape::hasCollision(*below, &player)
            && BlockShape::getShapeAt(*below, x, belowY, z, &player).mMaxY > (float) belowY + 1.0f)
            return behaviorAt(blocks, x, belowY, z);
        return behaviorAt(blocks, x, y, z);
    }

    void updateSupportingBlock(const BlockView &blocks, ServerPlayer &player, const AxisAlignedBB &box,
                               const Vector3f &feet, bool onGround, const Vector3f &requested) {
        if (!onGround) {
            player.clearSupportingBlock();
            return;
        }

        AxisAlignedBB probe = box;
        probe.mMinY -= SUPPORT_PROBE_MARGIN;
        Vector3i found;
        if (findSupportingBlock(blocks, player, probe, feet, found)
            || findSupportingBlock(blocks, player, probe.offset(-requested.x, 0.0f, -requested.z), feet, found)) {
            player.setSupportingBlock(found);
            return;
        }
        player.clearSupportingBlock();
    }

    float landingVelocity(const BlockBehavior &under, float velocityY) {
        const float bounced = -under.getLandingBounce() * velocityY;
        return std::fabs(bounced) < MIN_BOUNCE_VELOCITY ? 0.0f : bounced;
    }

    float reduceTowardEdge(float value) {
        if (value < EDGE_STEP && value >= -EDGE_STEP)
            return 0.0f;
        return value > 0.0f ? value - EDGE_STEP : value + EDGE_STEP;
    }

    // sneaking: shorten each axis, then both, until support remains under the box
    void avoidEdge(const BlockView &blocks, const Actor &actor, const AxisAlignedBB &box, Vector3f &velocity) {
        const AxisAlignedBB support = box.expand(-EDGE_INSET, 0.0f, -EDGE_INSET);
        const float drop = -STEP_HEIGHT * 1.01f;
        float x = velocity.x;
        float z = velocity.z;

        int32_t iterations = 0;
        while (x != 0.0f && !collides(blocks, support.offset(x, drop, 0.0f), &actor)) {
            x = ++iterations >= EDGE_MAX_ITERATIONS ? 0.0f : reduceTowardEdge(x);
        }

        iterations = 0;
        while (z != 0.0f && !collides(blocks, support.offset(0.0f, drop, z), &actor)) {
            z = ++iterations >= EDGE_MAX_ITERATIONS ? 0.0f : reduceTowardEdge(z);
        }

        iterations = 0;
        while (x != 0.0f && z != 0.0f && !collides(blocks, support.offset(x, drop, z), &actor)) {
            if (++iterations >= EDGE_MAX_ITERATIONS) {
                x = 0.0f;
                z = 0.0f;
                break;
            }
            x = reduceTowardEdge(x);
            z = reduceTowardEdge(z);
        }

        velocity.x = x;
        velocity.z = z;
    }
}

void PlayerCollisionSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &input = context.input;
    auto &abilities = context.abilities;
    auto &travel = context.travel;

    if (!context.player.findSimulatedBox(state.start, context.pose.mHeight, travel.box))
        travel.box = boxAt(state.start, context.pose.mHeight, context.pose.mWidth);
    const float sidewaysSpeed = std::hypot(state.velocity.x, state.velocity.z);
    Vector3f stuck;
    // spectators and creative flight ignore cobweb, powder snow and berry bush slowdown
    const bool slowdownImmune = abilities.spectator
                                || (abilities.flying && abilities.gameType == (int32_t) GameType::Creative);
    travel.isStuck = !slowdownImmune && stuckMultiplier(context.blocks, context.player, travel.box, stuck);
    if (travel.isStuck) {
        state.velocity.x *= stuck.x;
        state.velocity.y *= stuck.y;
        state.velocity.z *= stuck.z;
    }

    if (!abilities.flying && context.pose.mSneaking && !context.pose.mCrawling && state.onGround
        && state.velocity.y <= 0.0f)
        avoidEdge(context.blocks, context.player, travel.box, state.velocity);

    bool keepsHorizontalVelocity = false;
    if (abilities.spectator) {
        travel.box = travel.box.offset(state.velocity.x, state.velocity.y, state.velocity.z);
        travel.moved.mMoved = state.velocity;
    } else {
        const BlockCollisionEngine::Result moved = BlockCollisionEngine::move(
                context.blocks, travel.box, state.velocity, STEP_HEIGHT, state.onGround, abilities.flying,
                context.player.getFlags().get(ActorFlag::PushTowardsClosestSpace), context.autoClimb.scaffoldDescend,
                context.player.getCollisionRecovery(), &context.player);
        travel.box = moved.mBox;
        travel.moved.mRequested = moved.mRequested;
        travel.moved.mMoved = moved.mMoved;
        travel.moved.mCollidedX = moved.mCollidedX;
        travel.moved.mCollidedY = moved.mCollidedY;
        travel.moved.mCollidedZ = moved.mCollidedZ;
        travel.moved.mOnGround = moved.mOnGround;
        keepsHorizontalVelocity = moved.mKeepsHorizontalVelocity;
    }
    state.simulated = BlockCollisionEngine::feetOf(travel.box);
    context.player.setSimulatedBox(travel.box, state.simulated);
    const bool wasOnGround = state.onGround;
    state.onGround = travel.moved.mOnGround;
    ClientAcceptanceSystem::tick(context);

    updateSupportingBlock(context.blocks, context.player, travel.box, state.simulated, state.onGround, state.velocity);
    const BlockBehavior &under = behaviorUnder(context.blocks, state.simulated, context.player);
    travel.standsOnSlowingBlock = state.onGround && under.slowsWalking();

    if (travel.isStuck)
        state.velocity = Vector3f(0.0f, 0.0f, 0.0f);
    context.player.setHorizontalCollision(travel.moved.mCollidedX || travel.moved.mCollidedZ);

    if (travel.moved.mCollidedX && !keepsHorizontalVelocity)
        state.velocity.x = 0.0f;
    if (travel.moved.mCollidedZ && !keepsHorizontalVelocity)
        state.velocity.z = 0.0f;
    if (abilities.gliding && !context.waterTravel.active && !context.liquidTravel.lava
        && (travel.moved.mCollidedX || travel.moved.mCollidedZ))
        GlidingCollisionDamageSystem::hitWall(context.player, sidewaysSpeed,
                                              std::hypot(state.velocity.x, state.velocity.z));
    if (travel.moved.mCollidedY)
        state.velocity.y = wasOnGround || state.velocity.y >= 0.0f || input.pressingSneak
                                   ? 0.0f
                                   : landingVelocity(under, state.velocity.y);

    // a wall bump on a climbable lifts after the move; that tick skips gravity and vertical drag
    if (!abilities.flying && !abilities.gliding && !context.waterTravel.active && !context.liquidTravel.lava
        && (travel.moved.mCollidedX || travel.moved.mCollidedZ)) {
        const Block *inside = blockAt(context.blocks, state.simulated.x, state.simulated.y, state.simulated.z);
        if (inside != nullptr && inside->isClimbable()) {
            state.velocity.y = CLIMB_SPEED;
            context.autoClimb.climbing = true;
        }
    }
}

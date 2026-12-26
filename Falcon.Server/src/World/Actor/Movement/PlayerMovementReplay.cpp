#include "World/Actor/Movement/PlayerMovementReplay.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/DepenetrationComponent.h"
#include "World/Actor/Movement/BlockCollisionEngine.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Movement/Systems/BubbleColumnMovementSystem.h"
#include "World/Actor/Movement/Systems/ClimbOutOfLiquidSystem.h"
#include "World/Actor/Movement/Systems/GroundTravelSystem.h"
#include "World/Actor/Movement/Systems/LavaDragSystem.h"
#include "World/Actor/Movement/Systems/LavaTravelSystem.h"
#include "World/Actor/Movement/Systems/PlayerFrictionSystem.h"
#include "World/Actor/Movement/Systems/PlayerGravitySystem.h"
#include "World/Actor/Movement/Systems/PlayerGroundJumpSystem.h"
#include "World/Actor/Movement/Systems/PlayerLiquidContactSystem.h"
#include "World/Actor/Movement/Systems/PlayerLiquidCurrentSystem.h"
#include "World/Actor/Movement/Systems/PlayerLiquidJumpSystem.h"
#include "World/Actor/Movement/Systems/PlayerMoveRelativeSystem.h"
#include "World/Actor/Movement/Systems/PlayerPostTravelSystem.h"
#include "World/Actor/Movement/Systems/PlayerTravelPreparationSystem.h"
#include "World/Actor/Movement/Systems/PlayerTraversalSystem.h"
#include "World/Actor/Movement/Systems/SwimControlSystem.h"
#include "World/Actor/Movement/Systems/WaterDragSystem.h"
#include "World/Actor/Movement/Systems/WaterSinkInputSystem.h"
#include "World/Actor/Movement/Systems/WaterTravelSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/Components/BlockBehavior.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>

using namespace MovementPhysics;

namespace {
    constexpr PlayerMovementRegistry::Entity BODY = 0;
    // input locks: every movement, the lateral one, the jump
    constexpr int32_t LOCKED_MOVEMENT = 2;
    constexpr int32_t LOCKED_LATERAL = 4;
    constexpr int32_t LOCKED_JUMP = 6;

    PlayerAuthInputPacket inputOf(const HeldKeys &keys, int64_t tick) {
        PlayerAuthInputPacket input;
        input.mTick = tick;
        input.mRotation = keys.mRotation;
        // held down, the key jumps again on every landing
        if (keys.mJumping)
            input.mInputData = {(int32_t) PlayerAuthInputData::Jumping, (int32_t) PlayerAuthInputData::StartJumping};
        if (keys.mSinking)
            input.mInputData.push_back((int32_t) PlayerAuthInputData::WantDown);
        return input;
    }

    const BlockBehavior &behaviorUnder(const BlockView &blocks, const Vector3f &feet) {
        return behaviorAt(blocks, (int32_t) std::floor(feet.x), (int32_t) std::floor(feet.y - SUPPORT_PROBE_DEPTH),
                          (int32_t) std::floor(feet.z));
    }
}

HeldKeys PlayerMovementReplay::keysOf(const ServerPlayer &player, const PlayerAuthInputPacket &packet) {
    HeldKeys keys;
    const bool walks = !player.isInputLocked(LOCKED_MOVEMENT) && !player.isInputLocked(LOCKED_LATERAL);
    const float sideways = walks ? std::clamp(packet.mMotionX, -1.0f, 1.0f) : 0.0f;
    const float forward = walks ? std::clamp(packet.mMotionY, -1.0f, 1.0f) : 0.0f;
    const float length = std::sqrt(sideways * sideways + forward * forward);
    const float scale = IMPULSE_SCALE / std::max(1.0f, length);
    keys.mSideways = sideways * scale;
    keys.mForward = forward * scale;
    keys.mRotation = packet.mRotation;
    keys.mSprinting = player.getFlags().get(ActorFlag::Sprinting) && forward > 0.0f && length >= SPRINT_INPUT_AXIS
                      && std::fabs(sideways) <= SPRINT_INPUT_AXIS;
    keys.mJumping = !player.isInputLocked(LOCKED_MOVEMENT) && !player.isInputLocked(LOCKED_JUMP)
                    && (input(packet, PlayerAuthInputData::Jumping) || input(packet, PlayerAuthInputData::StartJumping)
                        || input(packet, PlayerAuthInputData::AutoJumpingInWater)
                        || input(packet, PlayerAuthInputData::AscendBlock));
    keys.mSneaking = input(packet, PlayerAuthInputData::Sneaking);
    keys.mSinking = input(packet, PlayerAuthInputData::WantDown) || input(packet, PlayerAuthInputData::WantDownSlow);
    return keys;
}

PlayerMovementReplay::PlayerMovementReplay(ServerNetworkHandler &owner, ServerPlayer &player, const HeldKeys &keys,
                                           int64_t inputTick)
        : mInput(inputOf(keys, inputTick)), mContext(_open(owner, player, keys)), mSprinting(keys.mSprinting) {
    mContext.input.sideways = keys.mSideways;
    mContext.input.forward = keys.mForward;
    mContext.input.jumpHeld = keys.mJumping;
    mContext.input.pressingSneak = keys.mSneaking;
}

PlayerMovementContext PlayerMovementReplay::_open(ServerNetworkHandler &owner, ServerPlayer &player,
                                                  const HeldKeys &keys) {
    mRegistry.prepare(BODY, mInput, mReported, player.getMovementValidator(), keys.mSprinting);
    return PlayerMovementContext(owner, player.getNetworkIdentifier(), player, owner.getLevelFor(player), mRegistry,
                                 BODY);
}

void PlayerMovementReplay::_begin(const Body &body) {
    ServerPlayer &player = mContext.player;
    const ActorFlags &flags = player.getFlags();

    mContext.state = {};
    mContext.state.start = body.mFeet;
    mContext.state.simulated = body.mFeet;
    mContext.state.velocity = body.mVelocity;
    mContext.state.onGround = body.mOnGround;
    mContext.state.jumpDelay = mContext.input.jumpHeld ? std::max(0, body.mJumpDelay - 1) : 0;

    mContext.abilities = {};
    mContext.abilities.gameType = player.getGameType();
    mContext.abilities.sprinting = mSprinting;
    mContext.abilities.swimming = flags.get(ActorFlag::Swimming);
    mContext.pose.mSneaking = flags.get(ActorFlag::Sneaking);
    mContext.pose.mCrawling = flags.get(ActorFlag::Crawling);
    mContext.pose.mHeight = player.getPoseHeight();
    mContext.pose.mWidth = player.getBodyWidth();
    mContext.contact = {};
    mContext.travel = {};
    mContext.autoClimb = {};
    mContext.waterTravel = {};
    mContext.liquidTravel = {};

    PlayerLiquidContactSystem::tick(mContext);
    // a push out of the water ends the swim
    mContext.abilities.swimming = mContext.abilities.swimming && mContext.waterTravel.active;
    PlayerTravelPreparationSystem::tick(mContext);
    WaterTravelSystem::tick(mContext);
    LavaTravelSystem::tick(mContext);
    GroundTravelSystem::tick(mContext);
}

void PlayerMovementReplay::advance(Body &body) {
    _begin(body);
    PlayerLiquidCurrentSystem::tick(mContext);
    WaterSinkInputSystem::tick(mContext);
    PlayerLiquidJumpSystem::tick(mContext);
    if (mContext.state.jumpDelay == 0)
        PlayerGroundJumpSystem::tick(mContext);
    SwimControlSystem::tick(mContext);
    PlayerMoveRelativeSystem::tick(mContext);
    BubbleColumnMovementSystem::tick(mContext);
    PlayerTraversalSystem::tick(mContext);
    _collide();
    _slowDown();

    body.mFeet = mContext.state.simulated;
    body.mVelocity = mContext.state.velocity;
    body.mOnGround = mContext.state.onGround;
    body.mJumpDelay = mContext.state.jumpDelay;
}

Vector3f PlayerMovementReplay::velocityAfter(const Body &before, const Vector3f &to, bool onGround) {
    _begin(before);
    SimulatedStateVector &state = mContext.state;
    state.velocity = Vector3f(to.x - before.mFeet.x, onGround ? 0.0f : to.y - before.mFeet.y, to.z - before.mFeet.z);

    Vector3f slowdown;
    if (stuckMultiplier(mContext.blocks, mContext.player,
                        boxAt(before.mFeet, mContext.pose.mHeight, mContext.pose.mWidth), slowdown))
        state.velocity = Vector3f();
    state.simulated = to;
    state.onGround = onGround;
    mContext.travel.box = boxAt(to, mContext.pose.mHeight, mContext.pose.mWidth);
    mContext.travel.standsOnSlowingBlock = onGround && behaviorUnder(mContext.blocks, to).slowsWalking();
    _slowDown();
    return state.velocity;
}

// what the server's own collision step does, less all it writes to the player
void PlayerMovementReplay::_collide() {
    const BlockView &blocks = mContext.blocks;
    const PlayerPoseComponent &pose = mContext.pose;
    SimulatedStateVector &state = mContext.state;
    PlayerTravelComponent &travel = mContext.travel;

    travel.box = boxAt(state.start, pose.mHeight, pose.mWidth);
    Vector3f slowdown;
    travel.isStuck = stuckMultiplier(blocks, mContext.player, travel.box, slowdown);
    if (travel.isStuck)
        state.velocity = Vector3f(state.velocity.x * slowdown.x, state.velocity.y * slowdown.y,
                                  state.velocity.z * slowdown.z);
    if (pose.mSneaking && !pose.mCrawling && state.onGround && state.velocity.y <= 0.0f)
        avoidEdge(blocks, mContext.player, travel.box, state.velocity);

    DepenetrationComponent recovery;
    const BlockCollisionEngine::Result moved =
            BlockCollisionEngine::move(blocks, travel.box, state.velocity, STEP_HEIGHT, state.onGround, false, false,
                                       mContext.autoClimb.scaffoldDescend, recovery, &mContext.player);
    travel.box = moved.mBox;
    travel.moved.mMoved = moved.mMoved;
    travel.moved.mCollidedX = moved.mCollidedX;
    travel.moved.mCollidedY = moved.mCollidedY;
    travel.moved.mCollidedZ = moved.mCollidedZ;
    travel.moved.mOnGround = moved.mOnGround;
    state.simulated = BlockCollisionEngine::feetOf(travel.box);
    const bool wasOnGround = state.onGround;
    state.onGround = moved.mOnGround;

    const BlockBehavior &under = behaviorUnder(blocks, state.simulated);
    travel.standsOnSlowingBlock = state.onGround && under.slowsWalking();
    if (travel.isStuck)
        state.velocity = Vector3f();
    if (moved.mCollidedX && !moved.mKeepsHorizontalVelocity)
        state.velocity.x = 0.0f;
    if (moved.mCollidedZ && !moved.mKeepsHorizontalVelocity)
        state.velocity.z = 0.0f;
    if (moved.mCollidedY)
        state.velocity.y = wasOnGround || state.velocity.y >= 0.0f || mContext.input.pressingSneak
                                   ? 0.0f
                                   : landingVelocity(under, state.velocity.y);

    if ((moved.mCollidedX || moved.mCollidedZ) && !mContext.waterTravel.active && !mContext.liquidTravel.lava) {
        const Block *inside = blockAt(blocks, state.simulated.x, state.simulated.y, state.simulated.z);
        if (inside != nullptr && inside->isClimbable()) {
            state.velocity.y = CLIMB_SPEED;
            mContext.autoClimb.climbing = true;
        }
    }
}

void PlayerMovementReplay::_slowDown() {
    WaterDragSystem::tick(mContext);
    LavaDragSystem::tick(mContext);
    PlayerGravitySystem::tick(mContext);
    PlayerFrictionSystem::tick(mContext);
    ClimbOutOfLiquidSystem::tick(mContext);
    PlayerPostTravelSystem::slowOnBlocks(mContext);
}

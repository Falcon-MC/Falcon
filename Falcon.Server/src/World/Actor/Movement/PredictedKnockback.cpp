#include "World/Actor/Movement/PredictedKnockback.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/DepenetrationComponent.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Movement/BlockCollisionEngine.h"
#include "World/Actor/Movement/MovementPhysics.h"
#include "World/Actor/Movement/PlayerMovementSimulator.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockView.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"

#include <cmath>

using namespace MovementPhysics;

namespace {
    constexpr int TICK_MILLISECONDS = 50;
    // of a wrong guess, what is left after each tick: the shown player slides to its real path, never jumps to it
    const float ERROR_KEPT = 0.7f;
    const float SETTLED_DISTANCE_SQUARED = 0.02f * 0.02f;
    // the first inputs of a push still report the ground it left
    const int64_t LANDING_INPUTS = 3;
    // a player falling further than the push threw it gets its real place back all the same
    const int64_t LONGEST_FLIGHT_INPUTS = 14;
    // faster than anything a hit does: a teleport between two inputs is no velocity
    const float MAX_REPORTED_STEP_SQUARED = 16.0f;

    Vector3f plus(const Vector3f &a, const Vector3f &b) {
        return Vector3f(a.x + b.x, a.y + b.y, a.z + b.z);
    }

    Vector3f minus(const Vector3f &a, const Vector3f &b) {
        return Vector3f(a.x - b.x, a.y - b.y, a.z - b.z);
    }

    float lengthSquared(const Vector3f &vector) {
        return vector.x * vector.x + vector.y * vector.y + vector.z * vector.z;
    }

    const Block *groundUnder(const BlockView &blocks, const Vector3f &feet) {
        return blockAt(blocks, feet.x, feet.y - GROUND_PROBE_DEPTH, feet.z);
    }

    // levitation, slow falling or gravity, then the drag of the air
    float fall(const ServerPlayer &player, float velocityY) {
        if (const MobEffectInstance *levitation = player.getEffects().get(MobEffectId::Levitation))
            return (velocityY * 0.8f + 0.01f * (float) levitation->level()) * GRAVITY_MULTIPLIER;
        const bool slow = velocityY < 0.0f && player.hasEffect(MobEffectId::SlowFalling);
        return (velocityY - (slow ? SLOW_FALLING_GRAVITY : GRAVITY)) * GRAVITY_MULTIPLIER;
    }
}

bool PredictedKnockback::helpsAtPing(int ping) const {
    if (ping > (int) MAX_LEAD_TICKS * TICK_MILLISECONDS)
        return false;
    return ping < 0 || ping >= TICK_MILLISECONDS || mActive;
}

uint32_t PredictedKnockback::push(const ServerPlayer &player, const Vector3f &motion) {
    if (!mActive) {
        mActive = true;
        mStep = 0;
        mPushes.clear();
        mShown = mReportedFeet = player.getPosition();
        mShownOnGround = player.isOnGround();
        // the others were shown the real place until now
        mHistory.fill(mShown);
    }
    mGivingBack = false;

    // a hit and its enchantment push in the same tick: the client keeps the last velocity
    if (!mPushes.empty() && !mPushes.back().mAcknowledged && mPushes.back().mStep == mStep)
        mPushes.pop_back();

    Push push;
    push.mNumber = ++mLastNumber;
    push.mStep = mStep;
    push.mMotion = motion;
    mPushes.push_back(push);
    return push.mNumber;
}

void PredictedKnockback::acknowledge(uint32_t number, int64_t lastReceivedInput) {
    for (Push &push: mPushes) {
        if (push.mNumber != number)
            continue;
        push.mAcknowledged = true;
        push.mLastInputBefore = lastReceivedInput;
    }
}

void PredictedKnockback::noteInput(const BlockView &blocks, const ServerPlayer &player,
                                   const PlayerAuthInputPacket &packet, const Vector3f &from, bool wasOnGround) {
    const float sideways = std::clamp(packet.mMotionX, -1.0f, 1.0f);
    const float forward = std::clamp(packet.mMotionY, -1.0f, 1.0f);
    const float length = std::sqrt(sideways * sideways + forward * forward);
    const float scale = IMPULSE_SCALE / std::max(1.0f, length);
    mHeld.mSideways = sideways * scale;
    mHeld.mForward = forward * scale;
    mHeld.mYaw = packet.mRotation.y;
    mHeld.mSprinting = player.getFlags().get(ActorFlag::Sprinting) && forward > 0.0f && length >= SPRINT_INPUT_AXIS
                       && std::fabs(sideways) <= SPRINT_INPUT_AXIS;
    mHeld.mJumping = packet.hasInputFlag((int32_t) PlayerAuthInputData::Jumping);
    if (!mActive)
        return;

    // read off the way it made, never taken from the client's word: a false velocity would only show the others
    // a player that is not there
    const Vector3f step = minus(player.getPosition(), from);
    if (lengthSquared(step) > MAX_REPORTED_STEP_SQUARED) {
        mReportedVelocity = Vector3f();
        return;
    }
    const float friction = AIR_FRICTION * (wasOnGround ? blockFriction(groundUnder(blocks, from)) : 1.0f);
    mReportedVelocity = Vector3f(step.x * friction, fall(player, player.isOnGround() ? 0.0f : step.y),
                                 step.z * friction);
}

void PredictedKnockback::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!mActive)
        return;
    if (!_canPredict(player)) {
        cancel();
        return;
    }

    const int64_t processed = player.getMovementInputs().lastProcessedTick();
    while (mPushes.size() > 1 && mPushes[1].isTaken(processed))
        mPushes.erase(mPushes.begin());

    // while the lead is given back the shown player lives every other tick
    if (!mGivingBack || (mGiveBackTicks++ & 1) != 0)
        ++mStep;

    // where the client's inputs have got to on the same count
    int64_t reached = mPushes.front().mStep;
    int64_t inputsSince = 0;
    size_t waiting = 0;
    if (mPushes.front().isTaken(processed)) {
        inputsSince = processed - mPushes.front().mLastInputBefore;
        reached += inputsSince;
        waiting = 1;
        if (mPushes.size() > 1)
            reached = std::min(reached, mPushes[1].mStep);
    }
    reached = std::clamp(reached, mStep - MAX_LEAD_TICKS, mStep);

    const bool allTaken = waiting == mPushes.size();
    if (!mGivingBack && allTaken
        && ((inputsSince >= LANDING_INPUTS && player.isOnGround()) || inputsSince >= LONGEST_FLIGHT_INPUTS)) {
        mGivingBack = true;
        mGiveBackTicks = 0;
    }

    const BlockView blocks(owner.getLevelFor(player), player);
    Body body{player.getPosition(), mReportedVelocity, player.isOnGround()};
    Vector3f moved = minus(body.mFeet, mReportedFeet);
    mReportedFeet = body.mFeet;
    for (int64_t step = reached; step < mStep; ++step) {
        for (size_t index = waiting; index < mPushes.size(); ++index) {
            const Push &push = mPushes[index];
            if (push.mStep == step || (step == reached && push.mStep < reached))
                body.mVelocity = push.mMotion;
        }
        const Vector3f before = body.mFeet;
        if (!_advance(blocks, player, body))
            break;
        moved = minus(body.mFeet, before);
    }

    const Vector3f error = minus(plus(mShown, moved), body.mFeet);
    const Vector3f kept(error.x * ERROR_KEPT, error.y * ERROR_KEPT, error.z * ERROR_KEPT);
    if (allTaken && reached == mStep && lengthSquared(kept) < SETTLED_DISTANCE_SQUARED) {
        cancel();
        return;
    }
    mShown = plus(body.mFeet, kept);
    mShownOnGround = body.mOnGround;
    _remember(mShown);
}

void PredictedKnockback::cancel() {
    mActive = false;
    mGivingBack = false;
    mPushes.clear();
}

bool PredictedKnockback::_canPredict(const ServerPlayer &player) {
    return !player.isDead() && !player.isRiding() && !player.isSleeping() && !player.isFlying()
           && !player.isSpectator() && !player.getFlags().get(ActorFlag::Gliding);
}

bool PredictedKnockback::_advance(const BlockView &blocks, const ServerPlayer &player, Body &body) const {
    const LiquidContact liquid = LiquidBlocksFetch::at(blocks, body.mFeet);
    if (liquid.water || liquid.lava)
        return false;

    float friction = AIR_FRICTION;
    float acceleration = mHeld.mSprinting ? SPRINT_AIR_SPEED : WALK_AIR_SPEED;
    if (body.mOnGround) {
        const Block *ground = groundUnder(blocks, body.mFeet);
        const float slip = blockFriction(ground);
        const float multiplier = ground == nullptr ? 1.0f : ground->getAccelerationFrictionMultiplier();
        friction *= slip;
        acceleration = PlayerMovementSimulator::groundAcceleration(player, slip * multiplier * AIR_FRICTION,
                                                                   mHeld.mSprinting);
        if (mHeld.mJumping) {
            body.mVelocity.y = std::max(JUMP_VELOCITY * jumpFactor(blocks, body.mFeet), body.mVelocity.y);
            if (mHeld.mSprinting) {
                body.mVelocity.x -= mojangSinDegrees(mHeld.mYaw) * 0.2f;
                body.mVelocity.z += mojangCosDegrees(mHeld.mYaw) * 0.2f;
            }
        }
    }
    moveRelative(body.mVelocity, mHeld.mSideways, mHeld.mForward, acceleration, mHeld.mYaw);
    const Block *inside = blockAt(blocks, body.mFeet.x, body.mFeet.y, body.mFeet.z);
    if (inside != nullptr && inside->isClimbable())
        body.mVelocity.y = std::max(body.mVelocity.y, -CLIMB_SPEED);

    const AxisAlignedBB box = boxAt(body.mFeet, player.getPoseHeight());
    Vector3f slowdown;
    const bool stuck = stuckMultiplier(blocks, player, box, slowdown);
    if (stuck)
        body.mVelocity = Vector3f(body.mVelocity.x * slowdown.x, body.mVelocity.y * slowdown.y,
                                  body.mVelocity.z * slowdown.z);

    DepenetrationComponent recovery;
    const BlockCollisionEngine::Result result = BlockCollisionEngine::move(
            blocks, box, body.mVelocity, STEP_HEIGHT, body.mOnGround, false, false, false, recovery, &player);
    body.mFeet = BlockCollisionEngine::feetOf(result.mBox);
    body.mOnGround = result.mOnGround;
    if (stuck)
        body.mVelocity = Vector3f();
    if (result.mCollidedX && !result.mKeepsHorizontalVelocity)
        body.mVelocity.x = 0.0f;
    if (result.mCollidedZ && !result.mKeepsHorizontalVelocity)
        body.mVelocity.z = 0.0f;
    if (result.mCollidedY)
        body.mVelocity.y = 0.0f;

    body.mVelocity.x *= friction;
    body.mVelocity.y = fall(player, body.mVelocity.y);
    body.mVelocity.z *= friction;
    return true;
}

void PredictedKnockback::_remember(const Vector3f &shown) {
    mHistory[mHistoryEnd] = shown;
    mHistoryEnd = (mHistoryEnd + 1) % HISTORY_TICKS;
}

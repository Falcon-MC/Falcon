#include "World/Actor/Movement/PredictedKnockback.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/PlayerMovementReplay.h"
#include "World/Actor/Player/ServerPlayer.h"

namespace {
    constexpr int TICK_MILLISECONDS = 50;
    // an input waits for its turn on the server, on top of the ping
    constexpr int64_t QUEUED_TICKS = 2;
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
}

bool PredictedKnockback::helpsAtPing(int ping, int maxPing) const {
    if (ping > maxPing)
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

void PredictedKnockback::noteInput(ServerNetworkHandler &owner, ServerPlayer &player,
                                   const PlayerAuthInputPacket &packet, const Vector3f &from, bool wasOnGround) {
    mKeys = PlayerMovementReplay::keysOf(player, packet);
    if (!mActive)
        return;

    // read off the way it made, never taken from the client's word: a false velocity would only show the others
    // a player that is not there
    const Vector3f step = minus(player.getPosition(), from);
    if (lengthSquared(step) > MAX_REPORTED_STEP_SQUARED) {
        mReportedVelocity = Vector3f();
        return;
    }
    PlayerMovementReplay::Body before;
    before.mFeet = from;
    before.mOnGround = wasOnGround;
    PlayerMovementReplay replay(owner, player, mKeys, packet.mTick);
    mReportedVelocity = replay.velocityAfter(before, player.getPosition(), player.isOnGround());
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
    const int maxPing = owner.getProperties().getPredictedKnockbackMaxPing();
    const int64_t longestLead = maxPing / TICK_MILLISECONDS + QUEUED_TICKS;
    reached = std::clamp(reached, mStep - longestLead, mStep);

    const bool allTaken = waiting == mPushes.size();
    if (!mGivingBack && allTaken
        && ((inputsSince >= LANDING_INPUTS && player.isOnGround()) || inputsSince >= LONGEST_FLIGHT_INPUTS)) {
        mGivingBack = true;
        mGiveBackTicks = 0;
    }

    PlayerMovementReplay replay(owner, player, mKeys, processed + 1);
    PlayerMovementReplay::Body body{player.getPosition(), mReportedVelocity, player.isOnGround(),
                                    player.getJumpDelay()};
    Vector3f moved = minus(body.mFeet, mReportedFeet);
    mReportedFeet = body.mFeet;
    for (int64_t step = reached; step < mStep; ++step) {
        for (size_t index = waiting; index < mPushes.size(); ++index) {
            const Push &push = mPushes[index];
            if (push.mStep == step || (step == reached && push.mStep < reached))
                body.mVelocity = push.mMotion;
        }
        const Vector3f before = body.mFeet;
        replay.advance(body);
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

void PredictedKnockback::_remember(const Vector3f &shown) {
    mHistory[mHistoryEnd] = shown;
    mHistoryEnd = (mHistoryEnd + 1) % HISTORY_TICKS;
}

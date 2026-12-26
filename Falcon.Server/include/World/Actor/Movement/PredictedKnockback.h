#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Actor/Movement/HeldKeys.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class PlayerAuthInputPacket;
class ServerNetworkHandler;
class ServerPlayer;

// experimental-predicted-knockback: a player a hit pushes flies off for the others at once, not a round trip later.
// each tick the push is replayed from the last place its client reported, for the ticks that client is late; the
// lead is given back once it has landed. the pushed player itself is told nothing of it
class PredictedKnockback {
public:
    static constexpr size_t HISTORY_TICKS = 24;

    // both in milliseconds. under a tick there is nothing to show earlier, unless a push is already shown; a negative
    // ping is not measured yet and may be long
    bool helpsAtPing(int ping, int maxPing) const;

    // the velocity its client was just sent; returns the number to acknowledge it by
    uint32_t push(const ServerPlayer &player, const Vector3f &motion);

    // its client has the push: inputs after the last one received carry it
    void acknowledge(uint32_t number, int64_t lastReceivedInput);

    // after an input moved the player away from `from`
    void noteInput(ServerNetworkHandler &owner, ServerPlayer &player, const PlayerAuthInputPacket &packet,
                   const Vector3f &from, bool wasOnGround);

    // once a tick, after the inputs and before the others are told
    void tick(ServerNetworkHandler &owner, ServerPlayer &player);

    void cancel();

    bool isActive() const {
        return mActive;
    }

    // feet, where the others see the player while active
    const Vector3f &getPosition() const {
        return mShown;
    }

    bool isOnGround() const {
        return mShownOnGround;
    }

    // any of the places the others were shown over the last ticks, the latest first
    template <typename Test>
    bool wasShownWhere(size_t ticks, Test &&test) const {
        for (size_t age = 0; age < std::min(ticks, HISTORY_TICKS); ++age) {
            if (test(mHistory[(mHistoryEnd + HISTORY_TICKS - 1 - age) % HISTORY_TICKS]))
                return true;
        }
        return false;
    }

private:
    struct Push {
        uint32_t mNumber = 0;
        int64_t mStep = 0;
        Vector3f mMotion;
        bool mAcknowledged = false;
        int64_t mLastInputBefore = 0;

        // some input the server has moved the player by carries it
        bool isTaken(int64_t lastProcessedInput) const {
            return mAcknowledged && lastProcessedInput > mLastInputBefore;
        }
    };

    static bool _canPredict(const ServerPlayer &player);

    void _remember(const Vector3f &shown);

    bool mActive = false;
    bool mGivingBack = false;
    int32_t mGiveBackTicks = 0;
    uint32_t mLastNumber = 0;
    // ticks shown since the first push
    int64_t mStep = 0;
    // the last one taken, then the ones still on their way
    std::vector<Push> mPushes;
    // on its last input
    HeldKeys mKeys;
    // left by the last input, for the next one
    Vector3f mReportedVelocity;
    Vector3f mReportedFeet;
    Vector3f mShown;
    bool mShownOnGround = false;
    std::array<Vector3f, HISTORY_TICKS> mHistory;
    size_t mHistoryEnd = 0;
};

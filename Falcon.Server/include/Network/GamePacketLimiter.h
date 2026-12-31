#pragma once

#include <chrono>

// what one player may send over time. Unlike PacketRateLimiter it credits the time the server was stuck: the packets
// that queued up meanwhile are read at once, and must not disconnect everyone
class GamePacketLimiter {
public:
    using Clock = std::chrono::steady_clock;

    explicit GamePacketLimiter(int perSecond, Clock::time_point now = Clock::now());

    bool tryAcquire(Clock::time_point now = Clock::now());

private:
    double mPerSecond;
    double mReserve;
    double mBudget;
    Clock::time_point mLastRefill;
};

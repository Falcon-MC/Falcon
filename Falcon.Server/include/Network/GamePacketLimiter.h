#pragma once

#include <chrono>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

// what one player may send over time. Unlike PacketRateLimiter it credits the time the server was stuck: the packets
// that queued up meanwhile are read at once, and must not disconnect everyone
class GamePacketLimiter {
public:
    using Clock = std::chrono::steady_clock;

    explicit GamePacketLimiter(int perSecond, Clock::time_point now = Clock::now());

    bool tryAcquire(Clock::time_point now = Clock::now());

    // what came in lately, by kind of packet: says what a refused player was sending
    void count(int32_t packetId, Clock::time_point now = Clock::now());

    std::vector<std::pair<int32_t, int32_t>> mostSent(size_t kinds) const;

private:
    double mPerSecond;
    double mReserve;
    double mBudget;
    Clock::time_point mLastRefill;
    Clock::time_point mCountedSince;
    std::unordered_map<int32_t, int32_t> mCounts;
};

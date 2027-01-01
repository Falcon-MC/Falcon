#include "Network/GamePacketLimiter.h"

#include <algorithm>

namespace {
    // the inputs of a five second lag spike, and as many other packets
    constexpr double RESERVE_SECONDS = 2.5;
    constexpr std::chrono::milliseconds REFILL_INTERVAL{50};
    constexpr std::chrono::seconds COUNTED_TIME{10};
}

GamePacketLimiter::GamePacketLimiter(int perSecond, Clock::time_point now)
        : mPerSecond((double) perSecond), mReserve(std::max(1.0, mPerSecond * RESERVE_SECONDS)), mBudget(mReserve),
          mLastRefill(now), mCountedSince(now) {}

void GamePacketLimiter::count(int32_t packetId, Clock::time_point now) {
    if (now - mCountedSince >= COUNTED_TIME) {
        mCounts.clear();
        mCountedSince = now;
    }
    ++mCounts[packetId];
}

std::vector<std::pair<int32_t, int32_t>> GamePacketLimiter::mostSent(size_t kinds) const {
    std::vector<std::pair<int32_t, int32_t>> sent(mCounts.begin(), mCounts.end());
    std::sort(sent.begin(), sent.end(), [](const auto &left, const auto &right) { return left.second > right.second; });
    if (sent.size() > kinds)
        sent.resize(kinds);
    return sent;
}

bool GamePacketLimiter::tryAcquire(Clock::time_point now) {
    // the time since the last refill is added over the reserve, the next refill takes back what is left of it
    if (now - mLastRefill >= REFILL_INTERVAL) {
        const double elapsed = std::chrono::duration<double>(now - mLastRefill).count();
        mBudget = std::min(mBudget, mReserve) + elapsed * mPerSecond;
        mLastRefill = now;
    }

    if (mBudget < 1.0)
        return false;
    mBudget -= 1.0;
    return true;
}

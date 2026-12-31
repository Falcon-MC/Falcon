#include "Network/GamePacketLimiter.h"

#include <algorithm>

namespace {
    // the inputs of a five second lag spike, and as many other packets
    constexpr double RESERVE_SECONDS = 2.5;
    constexpr std::chrono::milliseconds REFILL_INTERVAL{50};
}

GamePacketLimiter::GamePacketLimiter(int perSecond, Clock::time_point now)
        : mPerSecond((double) perSecond), mReserve(std::max(1.0, mPerSecond * RESERVE_SECONDS)), mBudget(mReserve),
          mLastRefill(now) {}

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

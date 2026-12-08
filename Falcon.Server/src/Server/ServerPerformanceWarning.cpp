#include "Server/ServerPerformanceWarning.h"

bool ServerPerformanceWarning::onTick(std::chrono::nanoseconds elapsed, std::chrono::steady_clock::time_point now,
                                      int thresholdMs, int cooldownMinutes) {
    if (thresholdMs <= 0 || elapsed <= std::chrono::milliseconds(thresholdMs) || now < mNextWarning)
        return false;

    mNextWarning = now + std::chrono::minutes(cooldownMinutes);
    return true;
}

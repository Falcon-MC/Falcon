#pragma once

#include <chrono>

// the dedicated server's warning to every player when one tick runs past server-performance-warning-threshold-ms,
// at most once per server-performance-warning-cooldown-minutes
class ServerPerformanceWarning {
public:
    static constexpr const char *MESSAGE = "multiplayer.serverPerformanceWarning";

    // true when this tick earns the warning; a threshold of 0 or less turns it off, a cooldown of 0 warns every slow
    // tick
    bool onTick(std::chrono::nanoseconds elapsed, std::chrono::steady_clock::time_point now, int thresholdMs,
                int cooldownMinutes);

private:
    std::chrono::steady_clock::time_point mNextWarning{};
};

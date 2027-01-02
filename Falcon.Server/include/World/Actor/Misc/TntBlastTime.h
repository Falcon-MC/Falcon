#pragma once

#include <algorithm>
#include <cstddef>

// how many tnt may go off in a tick for it to last no longer than max-tnt-tick-time, from what the last
// ticks took; all in milliseconds
class TntBlastTime {
public:
    size_t getAllowed(double maxTick, double lastTick) const {
        const double others = std::max(0.0, lastTick - mLastBlasts);
        // never none: waiting tnt cost time too, a server they slow down has to get rid of them
        const double left = std::max(maxTick - others, maxTick * LEAST_SHARE);
        return std::max(LEAST_BLASTS, (size_t) (left / mPerBlast));
    }

    // every tick, without blasts too
    void record(size_t blasts, double spent) {
        mLastBlasts = spent;
        if (blasts > 0)
            mPerBlast = std::max(SHORTEST_BLAST, mPerBlast + (spent / (double) blasts - mPerBlast) * NEWEST_WEIGHT);
    }

private:
    static constexpr double LEAST_SHARE = 0.25;
    static constexpr size_t LEAST_BLASTS = 4;
    static constexpr double NEWEST_WEIGHT = 0.3;
    static constexpr double SHORTEST_BLAST = 0.001;

    double mPerBlast = 0.5;
    double mLastBlasts = 0.0;
};

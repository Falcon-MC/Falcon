#pragma once

#include <cstdint>

// lifetime world generation counters, safe to touch from workers; the profiler reports deltas
namespace WorldGenMetrics {
    struct Snapshot {
        uint64_t mCacheLookups = 0;
        uint64_t mCacheHits = 0;
        uint64_t mCancelledRequests = 0;
        uint64_t mDiskLoads = 0;
        uint64_t mGenerations = 0;
        double mDiskLoadMs = 0.0;
        double mGenerateMs = 0.0;
    };

    void addCacheLookup();

    void addCacheHit();

    void addCancelledRequest();

    void addDiskLoad(double milliseconds);

    void addGeneration(double milliseconds);

    Snapshot snapshot();
}

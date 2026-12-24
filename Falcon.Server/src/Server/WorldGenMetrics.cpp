#include "Server/WorldGenMetrics.h"

#include <atomic>

namespace {
    std::atomic<uint64_t> gCacheLookups{0};
    std::atomic<uint64_t> gCacheHits{0};
    std::atomic<uint64_t> gCancelledRequests{0};
    std::atomic<uint64_t> gDiskLoads{0};
    std::atomic<uint64_t> gGenerations{0};
    std::atomic<uint64_t> gDiskLoadMicros{0};
    std::atomic<uint64_t> gGenerateMicros{0};
}

namespace WorldGenMetrics {
    void addCacheLookup() {
        gCacheLookups.fetch_add(1, std::memory_order_relaxed);
    }

    void addCacheHit() {
        gCacheHits.fetch_add(1, std::memory_order_relaxed);
    }

    void addCancelledRequest() {
        gCancelledRequests.fetch_add(1, std::memory_order_relaxed);
    }

    void addDiskLoad(double milliseconds) {
        gDiskLoads.fetch_add(1, std::memory_order_relaxed);
        gDiskLoadMicros.fetch_add((uint64_t) (milliseconds * 1000.0), std::memory_order_relaxed);
    }

    void addGeneration(double milliseconds) {
        gGenerations.fetch_add(1, std::memory_order_relaxed);
        gGenerateMicros.fetch_add((uint64_t) (milliseconds * 1000.0), std::memory_order_relaxed);
    }

    Snapshot snapshot() {
        Snapshot out;
        out.mCacheLookups = gCacheLookups.load(std::memory_order_relaxed);
        out.mCacheHits = gCacheHits.load(std::memory_order_relaxed);
        out.mCancelledRequests = gCancelledRequests.load(std::memory_order_relaxed);
        out.mDiskLoads = gDiskLoads.load(std::memory_order_relaxed);
        out.mGenerations = gGenerations.load(std::memory_order_relaxed);
        out.mDiskLoadMs = (double) gDiskLoadMicros.load(std::memory_order_relaxed) / 1000.0;
        out.mGenerateMs = (double) gGenerateMicros.load(std::memory_order_relaxed) / 1000.0;
        return out;
    }
}

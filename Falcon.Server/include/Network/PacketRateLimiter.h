#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

enum class RateLimitedPacket : uint8_t {
    Inbound,
    Command,
    Chat,
    FormResponse,
    Movement,
    ViolationWarning,
    Sound,
    Animate,
    Emote,
    ChunkRadius,
    SubChunk,
    PackResponse,
    Npc,
    Toggle,
    ScriptMessage,
    NbtTag,
    Count
};

class PacketRateLimiter {
public:
    using Rates = std::array<int, (size_t) RateLimitedPacket::Count>;

    explicit PacketRateLimiter(const Rates &perSecond);

    bool tryAcquire(RateLimitedPacket category, double cost = 1.0);

    // tokens a category can spend now, for a cost only known afterwards
    double getAvailable(RateLimitedPacket category);

    bool markFlooded();

private:
    struct Bucket {
        double mRate = 0.0;
        double mTokens = 0.0;
        std::chrono::steady_clock::time_point mLastRefill;
    };

    static void _refill(Bucket &bucket);

    std::array<Bucket, (size_t) RateLimitedPacket::Count> mBuckets;
    bool mFlooded = false;
};

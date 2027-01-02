#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

class Level;
class ServerActor;
class ServerNetworkHandler;

// the primed tnt ticked when max-tnt-per-tick or max-tnt-tick-time is set: the oldest first, the others wait
// with their fuse and their motion as they are
class TntTickLimit {
public:
    static const size_t ANY = SIZE_MAX;

    // perLevel: tnt each level ticks; blasts: tnt that may go off, all levels together
    void begin(ServerNetworkHandler &owner, const std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &actors,
               size_t perLevel, size_t blasts);

    bool holds(const Level &level, const ServerActor &actor) const;

private:
    struct Share {
        const Level *mLevel;
        std::vector<uint64_t> mRuntimeIds;
        uint64_t mLastTicked;
    };

    std::vector<Share> mShares;
    std::vector<uint64_t> mDue;
    uint64_t mLastDue = UINT64_MAX;
};

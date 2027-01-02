#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

class Level;
class ServerActor;
class ServerNetworkHandler;

// the primed tnt each level ticks when max-tnt-per-tick is set: the oldest first, the others wait with
// their fuse and their motion as they are
class TntTickLimit {
public:
    // limit: 0 holds nothing
    void begin(ServerNetworkHandler &owner, const std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &actors,
               size_t limit);

    bool holds(const Level &level, const ServerActor &actor) const;

private:
    struct Share {
        const Level *mLevel;
        std::vector<uint64_t> mRuntimeIds;
        uint64_t mLastTicked;
    };

    std::vector<Share> mShares;
};

#include "World/Actor/Misc/TntTickLimit.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
    // runtime ids are handed out in order: the lowest are the oldest
    uint64_t lastOfOldest(std::vector<uint64_t> &runtimeIds, size_t count) {
        if (runtimeIds.size() <= count)
            return UINT64_MAX;
        const auto last = runtimeIds.begin() + (std::ptrdiff_t) (count - 1);
        std::nth_element(runtimeIds.begin(), last, runtimeIds.end());
        return *last;
    }
}

void TntTickLimit::begin(ServerNetworkHandler &owner,
                         const std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &actors, size_t perLevel,
                         size_t blasts) {
    mShares.clear();
    mDue.clear();
    mLastDue = UINT64_MAX;
    if (perLevel == ANY && blasts == ANY)
        return;

    for (const auto &entry: actors) {
        const auto *tnt = dynamic_cast<const PrimedTntActor *>(entry.second.get());
        if (tnt == nullptr)
            continue;

        // one in a chunk not loaded never burns down: counted, it would keep its place for good
        Level &level = owner.getLevelFor(*tnt);
        const Vector3f position = tnt->getPosition();
        if (!level.isChunkResident((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4))
            continue;

        if (tnt->isAboutToExplode())
            mDue.push_back(tnt->getRuntimeId());
        if (perLevel == ANY)
            continue;

        auto share = std::find_if(mShares.begin(), mShares.end(),
                                  [&level](const Share &other) { return other.mLevel == &level; });
        if (share == mShares.end())
            share = mShares.insert(mShares.end(), Share{&level, {}, 0});
        share->mRuntimeIds.push_back(tnt->getRuntimeId());
    }

    for (Share &share: mShares)
        share.mLastTicked = lastOfOldest(share.mRuntimeIds, perLevel);
    mLastDue = lastOfOldest(mDue, blasts);
}

bool TntTickLimit::holds(const Level &level, const ServerActor &actor) const {
    const uint64_t runtimeId = actor.getRuntimeId();
    const auto share = std::find_if(mShares.begin(), mShares.end(),
                                    [&level](const Share &other) { return other.mLevel == &level; });
    const bool pastShare = share != mShares.end() && runtimeId > share->mLastTicked;
    if (!pastShare && runtimeId <= mLastDue)
        return false;

    const auto *tnt = dynamic_cast<const PrimedTntActor *>(&actor);
    return tnt != nullptr && (pastShare || tnt->isAboutToExplode());
}

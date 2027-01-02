#include "World/Actor/Misc/TntTickLimit.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

void TntTickLimit::begin(ServerNetworkHandler &owner,
                         const std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &actors, size_t limit) {
    mShares.clear();
    if (limit == 0)
        return;

    for (const auto &entry: actors) {
        const auto *tnt = dynamic_cast<const PrimedTntActor *>(entry.second.get());
        if (tnt == nullptr || !tnt->isAlive())
            continue;

        // one in a chunk not loaded never burns down: counted, it would keep its place for good
        Level &level = owner.getLevelFor(*tnt);
        const Vector3f position = tnt->getPosition();
        if (!level.isChunkResident((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4))
            continue;

        auto share = std::find_if(mShares.begin(), mShares.end(),
                                  [&level](const Share &other) { return other.mLevel == &level; });
        if (share == mShares.end())
            share = mShares.insert(mShares.end(), Share{&level, {}, 0});
        share->mRuntimeIds.push_back(tnt->getRuntimeId());
    }

    std::erase_if(mShares, [limit](const Share &share) { return share.mRuntimeIds.size() <= limit; });
    for (Share &share: mShares) {
        // runtime ids are handed out in order: the lowest are the oldest
        const auto last = share.mRuntimeIds.begin() + (std::ptrdiff_t) (limit - 1);
        std::nth_element(share.mRuntimeIds.begin(), last, share.mRuntimeIds.end());
        share.mLastTicked = *last;
    }
}

bool TntTickLimit::holds(const Level &level, const ServerActor &actor) const {
    for (const Share &share: mShares) {
        if (share.mLevel == &level)
            return actor.getRuntimeId() > share.mLastTicked && dynamic_cast<const PrimedTntActor *>(&actor) != nullptr;
    }
    return false;
}

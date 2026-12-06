#include "World/Actor/Mob/Passive/FoxActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>

FALCON_REGISTER_ACTOR(FoxActor, FoxActor::IDENTIFIER);

bool FoxActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const bool wasInLove = isInLove();
    const bool handled = PassiveActor::onInteract(owner, player);
    if (handled && !wasInLove && isInLove())
        mFedBy = player.getUniqueId();
    return handled;
}

Tag FoxActor::saveNbt() const {
    Tag data = PassiveActor::saveNbt();
    int32_t count = 0;
    for (const int64_t id: mTrustedPlayers) {
        if (id != 0)
            data.putLong("TrustedPlayer" + std::to_string(count++), id);
    }
    data.putInt("TrustedPlayersAmount", count);
    if (isInLove() && mFedBy != 0)
        data.putLong("FalconFedBy", mFedBy);
    return data;
}

void FoxActor::loadNbt(const Tag &data) {
    PassiveActor::loadNbt(data);
    mFedBy = isInLove() ? data.getLong("FalconFedBy", 0) : 0;
    mTrustedPlayers.fill(0);
    const int32_t count = std::clamp(data.getInt("TrustedPlayersAmount", 0), 0, (int32_t) mTrustedPlayers.size());
    for (int32_t index = 0; index < count; ++index)
        mTrustedPlayers[(size_t) index] = data.getLong("TrustedPlayer" + std::to_string(index), 0);
}

void FoxActor::inheritTrust(const FoxActor &firstParent, const FoxActor *secondParent) {
    mTrustedPlayers[0] = firstParent.mFedBy;
    const int64_t other = secondParent == nullptr ? 0 : secondParent->mFedBy;
    mTrustedPlayers[1] = other == mTrustedPlayers[0] ? 0 : other;
    if (mTrustedPlayers[0] != 0 || mTrustedPlayers[1] != 0)
        setPersistent(true);
}

bool FoxActor::trusts(const Actor &actor) const {
    const int64_t id = actor.getUniqueId();
    return actor.isPlayer() && id != 0 && std::find(mTrustedPlayers.begin(), mTrustedPlayers.end(), id)
                                              != mTrustedPlayers.end();
}

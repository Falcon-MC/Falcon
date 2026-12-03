#include "World/Actor/Mob/Passive/AllayActor.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>

FALCON_REGISTER_ACTOR(AllayActor, AllayActor::IDENTIFIER);

GameEventListener *AllayActor::getGameEventListener() {
    return getComponent("minecraft:vibration_listener") != nullptr ? this : nullptr;
}

std::optional<Vector3i> AllayActor::getFavoriteNoteBlock(ServerNetworkHandler &owner) {
    Level &level = owner.getLevelFor(*this);
    if (!mFavoriteNoteBlock.has_value() || mFavoriteLevel != &level || owner.getCurrentTick() >= mFavoriteUntil) {
        mFavoriteNoteBlock.reset();
        return std::nullopt;
    }

    const Vector3i &position = *mFavoriteNoteBlock;
    const BlockState *block = level.peekBlockPtr(position.x, position.y, position.z);
    if (block == nullptr)
        return std::nullopt;
    if (block->mName != BlockNames::NOTEBLOCK)
        mFavoriteNoteBlock.reset();
    return mFavoriteNoteBlock;
}

void AllayActor::handleGameEvent(Level &level, const GameEvent &event, const GameEventContext &context) {
    if (&event != &GameEvents::NOTE_BLOCK_PLAY || level.getOwner() == nullptr)
        return;

    ServerNetworkHandler &owner = *level.getOwner();
    const auto &where = context.mPosition;
    const Vector3i position((int32_t) std::floor(where.x), (int32_t) std::floor(where.y),
                            (int32_t) std::floor(where.z));
    const auto favorite = getFavoriteNoteBlock(owner);
    if (favorite.has_value() && *favorite != position)
        return;

    const json::Value *stayNear = getComponent("minecraft:behavior.stay_near_noteblock");
    const json::Value *listenTime = stayNear == nullptr ? nullptr : stayNear->get("listen_time");
    const int64_t seconds = listenTime == nullptr ? 30 : std::max(0, listenTime->integer(30));
    mFavoriteNoteBlock = position;
    mFavoriteLevel = &level;
    mFavoriteUntil = owner.getCurrentTick() + seconds * 20;
}

bool AllayActor::getPosition(Level &, Vector3f &position) const {
    position = getPosition();
    return isAlive();
}

uint32_t AllayActor::getRange() const {
    return 16;
}

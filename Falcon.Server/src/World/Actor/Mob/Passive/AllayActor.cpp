#include "World/Actor/Mob/Passive/AllayActor.h"

#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/JukeboxBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <algorithm>
#include <cmath>

FALCON_REGISTER_ACTOR(AllayActor, AllayActor::IDENTIFIER);

namespace {
    constexpr int32_t DUPLICATION_COOLDOWN = 5 * 60 * 20;
    constexpr int32_t MUSIC_CHECK_TICKS = 10;
    constexpr float MUSIC_RANGE = 10.0f;
    constexpr const char *DUPLICATION_COOLDOWN_TAG = "AllayDuplicationCooldown";
    constexpr const char *FAVORITE_NOTE_BLOCK_TAG = "FalconFavoriteNoteBlock";
    constexpr const char *FAVORITE_TICKS_TAG = "FalconFavoriteNoteBlockTicks";
}

void AllayActor::tick(ServerNetworkHandler &owner) {
    if (mFavoriteNoteBlock.has_value() && (!_isInFavoriteLevel() || --mFavoriteTicks <= 0))
        mFavoriteNoteBlock.reset();
    PassiveActor::tick(owner);
    if (mDuplicationCooldown > 0)
        --mDuplicationCooldown;
    if (!isAlive() || (owner.getCurrentTick() + getRuntimeId()) % MUSIC_CHECK_TICKS != 0)
        return;

    const bool dancing = _hearsJukebox(owner.getLevelFor(*this));
    if (dancing != getFlags().get(ActorFlag::Dancing)) {
        getFlags().set(ActorFlag::Dancing, dancing);
        owner.syncActorFlags(*this);
    }
}

bool AllayActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const ItemStack &held = player.getInventory().getItemInHand();
    Level &level = owner.getLevelFor(*this);
    if (held.isAir() || held.mDefinition->getIdentifier() != "minecraft:amethyst_shard" || !_hearsJukebox(level))
        return PassiveActor::onInteract(owner, player);
    if (mDuplicationCooldown > 0)
        return true;

    mDuplicationCooldown = DUPLICATION_COOLDOWN;
    ServerActor *duplicate = owner.spawnActor(level, IDENTIFIER, getPosition(), [](ServerActor &actor) {
        auto &allay = static_cast<AllayActor &>(actor);
        allay.mDuplicationCooldown = DUPLICATION_COOLDOWN;
        allay.getFlags().set(ActorFlag::Dancing, true);
    });
    if (duplicate == nullptr) {
        mDuplicationCooldown = 0;
        return false;
    }

    player.consumeOneHeldItem();
    owner.playLevelSound(level, "chime.amethyst_block", getPosition(), getIdentifier());
    owner.broadcastActorEvent(*this, EntityEventType::LoveHearts);
    return true;
}

Tag AllayActor::saveNbt() const {
    Tag data = PassiveActor::saveNbt();
    data.putInt(DUPLICATION_COOLDOWN_TAG, mDuplicationCooldown);
    if (mFavoriteNoteBlock.has_value() && _isInFavoriteLevel()) {
        const Vector3i &position = *mFavoriteNoteBlock;
        data.put(FAVORITE_NOTE_BLOCK_TAG, Tag::ofIntArray({position.x, position.y, position.z}));
        data.putLong(FAVORITE_TICKS_TAG, mFavoriteTicks);
    }
    return data;
}

void AllayActor::loadNbt(const Tag &data) {
    PassiveActor::loadNbt(data);
    mDuplicationCooldown = std::clamp(data.getInt(DUPLICATION_COOLDOWN_TAG, 0), 0, DUPLICATION_COOLDOWN);
    getFlags().set(ActorFlag::Dancing, false);
    mFavoriteTicks = data.getLong(FAVORITE_TICKS_TAG);
    mFavoriteNoteBlock.reset();
    mFavoriteLevel.reset();
    const Tag *noteBlock = data.get(FAVORITE_NOTE_BLOCK_TAG);
    if (mFavoriteTicks > 0 && noteBlock != nullptr && noteBlock->getType() == Tag::Type::IntArray) {
        const auto &position = noteBlock->asIntArray();
        if (position.size() == 3)
            mFavoriteNoteBlock.emplace(position[0], position[1], position[2]);
    }
}

bool AllayActor::_hearsJukebox(Level &level) const {
    const Vector3f &position = getPosition();
    const int32_t minX = (int32_t) std::floor(position.x - MUSIC_RANGE) >> 4;
    const int32_t maxX = (int32_t) std::floor(position.x + MUSIC_RANGE) >> 4;
    const int32_t minZ = (int32_t) std::floor(position.z - MUSIC_RANGE) >> 4;
    const int32_t maxZ = (int32_t) std::floor(position.z + MUSIC_RANGE) >> 4;
    bool playing = false;
    for (int32_t x = minX; x <= maxX && !playing; ++x) {
        for (int32_t z = minZ; z <= maxZ && !playing; ++z) {
            level.getBlockActors().forEachInChunk(x, z, [&](BlockActor &blockActor) {
                const auto *jukebox = dynamic_cast<const JukeboxBlockActor *>(&blockActor);
                playing = playing || (jukebox != nullptr && jukebox->isPlaying()
                          && VectorMath::distanceSquared(position, VectorMath::centerOf(jukebox->getPosition()))
                             <= MUSIC_RANGE * MUSIC_RANGE);
            });
        }
    }
    return playing;
}

GameEventListener *AllayActor::getGameEventListener() {
    return getComponent("minecraft:vibration_listener") != nullptr ? this : nullptr;
}

bool AllayActor::_isInFavoriteLevel() const {
    return !mFavoriteLevel.has_value() || *mFavoriteLevel == std::pair(getWorldId(), getDimension());
}

std::optional<Vector3i> AllayActor::getFavoriteNoteBlock(ServerNetworkHandler &owner) {
    if (!mFavoriteNoteBlock.has_value() || !_isInFavoriteLevel()) {
        mFavoriteNoteBlock.reset();
        return std::nullopt;
    }

    mFavoriteLevel.emplace(getWorldId(), getDimension());
    Level &level = owner.getLevelFor(*this);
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
    if (seconds > 0) {
        mFavoriteNoteBlock = position;
        mFavoriteLevel.emplace(getWorldId(), getDimension());
        mFavoriteTicks = seconds * 20;
    }
}

bool AllayActor::getPosition(Level &, Vector3f &position) const {
    position = getPosition();
    return isAlive();
}

uint32_t AllayActor::getRange() const {
    return 16;
}

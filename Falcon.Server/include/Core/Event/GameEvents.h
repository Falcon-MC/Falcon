#pragma once

#include "Core/Event/Event.h"
#include "Core/Math/Vector3i.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Level/Block/BlockState.h"

#include <optional>

#include <string>
#include <vector>

class ServerPlayer;

struct PlayerChatBeforeEvent : public CancellableEvent {
    ServerPlayer &mSender;
    std::string mMessage;
    // a message sent to these players only (/tell, a channel); broadcast chat leaves it null
    const std::vector<ServerPlayer *> *mTargets = nullptr;
    // the channel it is said in, empty for the public chat and /tell
    std::string mChannel;

    PlayerChatBeforeEvent(ServerPlayer &sender, std::string message) : mSender(sender), mMessage(std::move(message)) {}
};

struct PlayerChatAfterEvent : public Event {
    ServerPlayer &mSender;
    std::string mMessage;
    const std::vector<ServerPlayer *> *mTargets = nullptr;
    std::string mChannel;

    PlayerChatAfterEvent(ServerPlayer &sender, std::string message) : mSender(sender), mMessage(std::move(message)) {}
};

struct PlayerBreakBlockBeforeEvent : public CancellableEvent {
    ServerPlayer &mPlayer;
    Vector3i mBlockPosition;

    PlayerBreakBlockBeforeEvent(ServerPlayer &player, const Vector3i &position)
            : mPlayer(player), mBlockPosition(position) {}
};

struct PlayerBreakBlockAfterEvent : public Event {
    ServerPlayer &mPlayer;
    Vector3i mBlockPosition;
    std::string mBrokenBlockIdentifier;

    // the block as it stood, states included; unset when only the identifier is known
    std::optional<BlockState> mBrokenState;
    // the held item before the break and after the tool took its wear
    ItemStack mItemBeforeBreak;
    ItemStack mItemAfterBreak;

    PlayerBreakBlockAfterEvent(ServerPlayer &player, const Vector3i &position, std::string identifier)
            : mPlayer(player), mBlockPosition(position), mBrokenBlockIdentifier(std::move(identifier)) {}

    PlayerBreakBlockAfterEvent(ServerPlayer &player, const Vector3i &position, const BlockState &state)
            : mPlayer(player), mBlockPosition(position), mBrokenBlockIdentifier(state.mName), mBrokenState(state) {}
};

struct PlayerSpawnAfterEvent : public Event {
    ServerPlayer &mPlayer;
    bool mInitialSpawn;

    PlayerSpawnAfterEvent(ServerPlayer &player, bool initialSpawn) : mPlayer(player), mInitialSpawn(initialSpawn) {}
};

struct PlayerJoinAfterEvent : public Event {
    ServerPlayer &mPlayer;

    explicit PlayerJoinAfterEvent(ServerPlayer &player) : mPlayer(player) {}
};

// the join or leave message about to go out: mDefault while it is the game's own translation, which mMessage gives
// in English; an empty replacement sends nothing
struct PlayerJoinMessageBeforeEvent : public Event {
    ServerPlayer &mPlayer;
    std::string mMessage;
    bool mDefault = true;

    PlayerJoinMessageBeforeEvent(ServerPlayer &player, std::string message)
            : mPlayer(player), mMessage(std::move(message)) {}
};

struct PlayerLeaveMessageBeforeEvent : public Event {
    ServerPlayer &mPlayer;
    std::string mMessage;
    bool mDefault = true;
    // the kick reason, or what the connection gave
    std::string mReason;

    PlayerLeaveMessageBeforeEvent(ServerPlayer &player, std::string message, std::string reason)
            : mPlayer(player), mMessage(std::move(message)), mReason(std::move(reason)) {}
};

struct PlayerLeaveAfterEvent : public Event {
    std::string mPlayerName;
    ServerPlayer *mPlayer;

    PlayerLeaveAfterEvent(std::string playerName, ServerPlayer *player)
            : mPlayerName(std::move(playerName)), mPlayer(player) {}
};

struct PlayerPlaceBlockAfterEvent : public Event {
    ServerPlayer &mPlayer;
    Vector3i mBlockPosition;
    std::string mBlockIdentifier;

    PlayerPlaceBlockAfterEvent(ServerPlayer &player, const Vector3i &position, std::string identifier)
            : mPlayer(player), mBlockPosition(position), mBlockIdentifier(std::move(identifier)) {}
};

struct PlayerGameModeChangeAfterEvent : public Event {
    ServerPlayer &mPlayer;
    int32_t mFromGameMode;
    int32_t mToGameMode;

    PlayerGameModeChangeAfterEvent(ServerPlayer &player, int32_t from, int32_t to)
            : mPlayer(player), mFromGameMode(from), mToGameMode(to) {}
};

struct EntityHurtAfterEvent : public Event {
    ServerPlayer &mHurtEntity;
    float mDamage;
    std::string mCause;

    EntityHurtAfterEvent(ServerPlayer &hurtEntity, float damage, std::string cause)
            : mHurtEntity(hurtEntity), mDamage(damage), mCause(std::move(cause)) {}
};

struct EntityDieAfterEvent : public Event {
    ServerPlayer &mDeadEntity;
    std::string mCause;

    EntityDieAfterEvent(ServerPlayer &deadEntity, std::string cause)
            : mDeadEntity(deadEntity), mCause(std::move(cause)) {}
};

struct ItemUseAfterEvent : public Event {
    ServerPlayer &mPlayer;
    std::string mItemIdentifier;
    const ItemStack mItemStack;

    ItemUseAfterEvent(ServerPlayer &player, const ItemStack &item)
            : mPlayer(player), mItemIdentifier(item.mDefinition->getIdentifier()), mItemStack(item) {}
};

struct PlayerHotbarSelectedSlotChangeAfterEvent : public Event {
    ServerPlayer &mPlayer;
    int32_t mNewSlotSelected;
    int32_t mPreviousSlotSelected;
    std::string mItemIdentifier;

    PlayerHotbarSelectedSlotChangeAfterEvent(ServerPlayer &player, int32_t newSlot, int32_t previousSlot,
                                             std::string identifier)
            : mPlayer(player), mNewSlotSelected(newSlot), mPreviousSlotSelected(previousSlot),
              mItemIdentifier(std::move(identifier)) {}
};

struct EntityItemPickupAfterEvent : public Event {
    ServerPlayer &mEntity;
    std::string mItemIdentifier;
    int32_t mCount;

    EntityItemPickupAfterEvent(ServerPlayer &entity, std::string identifier, int32_t count)
            : mEntity(entity), mItemIdentifier(std::move(identifier)), mCount(count) {}
};

struct ItemStartUseAfterEvent : public Event {
    ServerPlayer &mSource;
    std::string mItemIdentifier;
    int32_t mUseDuration;

    ItemStartUseAfterEvent(ServerPlayer &source, std::string identifier, int32_t useDuration)
            : mSource(source), mItemIdentifier(std::move(identifier)), mUseDuration(useDuration) {}
};

struct ItemCompleteUseAfterEvent : public Event {
    ServerPlayer &mSource;
    std::string mItemIdentifier;
    int32_t mUseDuration;

    ItemCompleteUseAfterEvent(ServerPlayer &source, std::string identifier, int32_t useDuration)
            : mSource(source), mItemIdentifier(std::move(identifier)), mUseDuration(useDuration) {}
};

struct EffectAddAfterEvent : public Event {
    ServerPlayer &mEntity;
    int32_t mEffectId;
    int32_t mAmplifier;
    int32_t mDurationTicks;
    bool mInfinite;
    bool mParticles;
    bool mAmbient;

    EffectAddAfterEvent(ServerPlayer &entity, int32_t effectId, int32_t amplifier, int32_t durationTicks,
                        bool infinite = false, bool particles = false, bool ambient = false)
            : mEntity(entity), mEffectId(effectId), mAmplifier(amplifier), mDurationTicks(durationTicks),
              mInfinite(infinite), mParticles(particles), mAmbient(ambient) {}
};

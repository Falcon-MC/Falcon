#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <falcon/falcon_api.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Actor;
class ItemStack;
class Level;
class ServerPlayer;
struct HitKnockback;
struct LoadedPlugin;
struct ResourcePackOffer;

// registered while it exists: a handle kept past its dispatch is refused, not read
struct PluginEvent {
    PluginEvent();

    ~PluginEvent();

    PluginEvent(const PluginEvent &) = delete;

    PluginEvent &operator=(const PluginEvent &) = delete;

    static bool exists(const PluginEvent *event);

    // whether the item is one this event lends: its item, its result or one of its drops
    bool lends(const ItemStack *item) const;

    bool lendsDrop(const ItemStack *item) const;

    FalconEventType mType = 0;
    const LoadedPlugin *mSubjectPlugin = nullptr;
    bool mCancellable = false;
    bool mCancelled = false;
    bool mMonitor = false;
    // fields shown to plugins that the game does not read back: their setters do nothing
    bool mResultReadOnly = false;
    bool mBlocksReadOnly = false;
    bool mBlocksReplaced = false;
    bool mDataReadOnly = false;
    bool mPacketReadOnly = false;
    ServerPlayer *mPlayer = nullptr;
    std::string *mMessage = nullptr;
    // the join or leave message is still the game's own translation
    bool mMessageDefault = false;
    // a chat message: the channel it is said in, empty for the public chat
    std::string mChatChannel;
    Actor *mEntity = nullptr;
    Actor *mAttacker = nullptr;
    Vector3i mBlockPosition;
    uint32_t mBlockFace = 0;
    std::string mBlockName;
    double mAmount = 0.0;
    std::string mCause;
    Vector3f mFrom;
    Vector3f mTo;
    bool mToChanged = false;
    ItemStack *mItem = nullptr;
    uint32_t mPacketId = 0;
    std::string *mPacketData = nullptr;
    Level *mLevel = nullptr;
    Actor *mTarget = nullptr;
    Vector3f mPosition;
    std::vector<Vector3i> *mBlocks = nullptr;
    int32_t mGameMode = 0;
    int32_t mPreviousGameMode = 0;
    uint32_t mDimension = 0;
    uint32_t mPreviousDimension = 0;
    uint64_t mTick = 0;
    std::string mSourceContainer;
    int32_t mSourceSlot = -1;
    std::string mDestinationContainer;
    int32_t mDestinationSlot = -1;
    std::string mCustomName;
    std::string mCustomData;
    bool mState = false;
    double mPreviousAmount = 0.0;
    std::string mPreviousBlockName;
    int32_t mChunkX = 0;
    int32_t mChunkZ = 0;
    ItemStack *mResult = nullptr;
    std::string mWorldName;
    std::string mPreviousWorldName;
    std::string mAddress;
    std::string mTransport;
    uint64_t mClientGuid = 0;
    uint32_t mMtuSize = 0;
    const std::string *mClientData = nullptr;
    uint32_t mFormId = 0;
    std::string mFormResponse;
    bool mHasEffect = false;
    FalconEffect mEffect{};
    // what a break or a death drops, and the experience; null for the events that drop nothing
    std::vector<ItemStack> *mDrops = nullptr;
    bool mDropsReplaced = false;
    int32_t *mExperience = nullptr;
    // a death: whether the player keeps their items and experience
    bool *mKeepInventory = nullptr;
    bool *mKeepExperience = nullptr;
    // a hit: the push it gives
    HitKnockback *mKnockback = nullptr;
    // a hit: the ticks it leaves its target immune
    int32_t *mImmunityTicks = nullptr;
    std::shared_ptr<const ResourcePackOffer> *mResourcePackOffer = nullptr;
};

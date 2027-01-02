#pragma once

#include "World/Level/Storage/SaveJournal.h"
#include "Core/Event/EventBus.h"
#include "Network/ChunkPacketCache.h"
#include "Network/ClientProbe.h"
#include "Network/PacketMiddlewares.h"
#include "Network/PacketRateLimiter.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Protocol/Packets/CreativeContentPacket.h"
#include "Protocol/Packets/LoginPacket.h"
#include "Protocol/Packets/SetScorePacket.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/DataStoreTypes.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "Protocol/Types/ItemStack.h"
#include "Resources/ResourcePackManager.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/ScriptEngine.h"
#include "Server/AllowList.h"
#include "Server/BanList.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Functions/FunctionManager.h"
#include "Server/Commands/CommandLists.h"
#include "Server/MessageChannels.h"
#include "Server/MuteList.h"
#include "Server/OpList.h"
#include "Server/Profiler.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/DynamicPropertyValue.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Movement/PlayerMovementRegistry.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Spawn/NaturalSpawner.h"
#include "World/Inventory/RecipeUnlocking.h"
#include "World/Level/Biome/BiomeRegistry.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "World/Level/WorldManager.h"
#include "World/Scores/ScoreTags.h"
#include "World/Scores/Scoreboard.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// only for the sources of the handler itself: the others read ServerNetworkHandler.h, and the types they use
struct ServerNetworkHandler::PlayerVisibilityState {
    ServerPlayer *mPlayer = nullptr;
    uint32_t mWorld = 0;
    DimensionType mDimension = DimensionType::Overworld;
    int32_t mChunkX = 0;
    int32_t mChunkZ = 0;
    bool mSpawned = false;
    bool mPopulated = false;
    bool mRefresh = false;
    bool mDirty = false;
    bool mSeen = false;
    std::string mUuid;
    size_t mVisibleCount = 0;
};

struct ServerNetworkHandler::LingeringCloud {
    int32_t mPotionId;
    int32_t mAge;
    int32_t mWaitTime;
    int32_t mDuration;
    int32_t mNextApply;
    int32_t mReapplicationDelay;
    float mRadius;
    float mRadiusPerTick;
    float mRadiusOnUse;
    Vector3f mPosition;
    DimensionType mDimension = DimensionType::Overworld;
    uint32_t mWorldId = 0;
    int64_t mOwnerUniqueId = -1;
    std::optional<std::vector<MobEffectInstance>> mEffects;
    // the age from which it can reach each one again
    std::unordered_map<int64_t, int32_t> mNextVictims;
};

struct ServerNetworkHandler::DataDrivenScreen {
    std::string mProperty;
    DataStoreChangeValue mValue;
    int32_t mUpdateCount = 0;
    // the update count last resent to a stale client write: one resend per count
    int32_t mResentUpdateCount = 0;
    std::unordered_map<std::string, int32_t> mPathUpdateCounts;
    std::unordered_set<std::string> mWritable;
    DataDrivenScreenCallbacks mCallbacks;
    // a programmatic close reason is only believed once the server sent the close
    bool mCloseRequested = false;
};

struct ServerNetworkHandler::ChunkAdmission {
    uint64_t mNextPlayer = 0;
    unsigned mRemaining = 0;
    std::vector<ServerPlayer *> mPlayers;
};

struct ServerNetworkHandler::LoginAwaitingKeys {
    NetworkIdentifier mId;
    LoginPacket mPacket;
    std::chrono::steady_clock::time_point mReceived;
};

struct ServerNetworkHandler::DepartedPlayer {
    std::string mName;
    std::string mXuid;
    Tag mData;
    std::vector<std::pair<const Level *, int64_t>> mTouchedColumns;
};

struct ServerNetworkHandler::HeldUnload {
    struct SavedItem {
        int64_t mColumn = 0;
        int32_t mCount = 0;
    };

    std::unordered_set<int64_t> mColumns;
    // the items on the ground of these columns in the last checkpoint: nothing ticks there, they need no other one
    std::unordered_map<int64_t, SavedItem> mSavedItems;
};

struct ServerNetworkHandler::HeldLogin {
    NetworkIdentifier mId;
    uint64_t mRuntimeId = 0;
};

// the scores of one objective that changed since the last flush, each once
struct ServerNetworkHandler::ScoreChanges {
    std::string mObjective;
    bool mSidebarOnly = false;
    SetScorePacket mPacket;
    // by identity, its place in the packet
    std::unordered_map<int64_t, size_t> mPlaces;
};

// built and destroyed in the order of the members, which name each other: the worlds before the players in them, the actors
// before the scripts that hold them
struct ServerNetworkHandler::State {
    explicit State(ServerNetworkHandler &owner);

    BlockDefinitionRegistry mBlockDefinitions;
    ItemDefinitionRegistry mItemDefinitions;
    PacketCodecContext mCodecContext;
    std::unordered_map<int, std::unique_ptr<PacketCodecContext>> mProtocolContexts;
    PropertiesSettings mProperties;
    std::unordered_set<std::string> mScriptGameRules;
    WorldManager mWorlds;
    BiomeRegistry mBiomes;
    std::vector<CreativeItemGroup> mCreativeGroups;
    std::vector<CreativeItemData> mCreativeItems;
    CraftingDataPacket mCachedCraftingData;
    std::vector<ItemStack> mRecipeOutputs;
    std::unordered_map<int32_t, std::string> mVanillaRecipeIds;
    RecipeUnlockIndex mRecipeUnlockIndex;
    std::unordered_map<int32_t, uint32_t> mStonecutterRecipeIndices;
    PlayerDataProvider mPlayerData;
    SaveJournal mSaveJournal;
    bool mSavingCheckpoint = false;
    bool mNotifyingWorldSave = false;
    // gone from the server, not in a checkpoint yet
    std::vector<DepartedPlayer> mDepartedPlayers;
    bool mDepartedSaveDue = false;
    // levels with columns waiting for the end of a save to unload
    std::unordered_set<const Level *> mDeferredUnloads;
    // the columns among them that need a checkpoint first
    std::unordered_map<const Level *, HeldUnload> mHeldUnloads;
    // players back before the save of their last leave could start
    std::vector<HeldLogin> mHeldLogins;
    PacketMiddlewares mMiddlewares;
    OpList mOps;
    AllowList mAllowList;
    BanList mBanList;
    BanList mIpBanList;
    MuteList mMuteList;
    ResourcePackManager mResourcePacks;
    CommandMap mCommands;
    std::unordered_map<NetworkIdentifier, ServerPlayer, NetworkIdentifier::Hasher> mPlayers;
    std::unique_ptr<PlayerMovementRegistry> mPlayerMovementRegistry;
    std::unordered_map<int64_t, std::unique_ptr<ServerActor>> mActors;
    std::unordered_map<int64_t, std::vector<ServerActor *>> mActorIndex;
    std::unordered_map<int64_t, std::vector<ServerPlayer *>> mPlayerIndex;
    std::unordered_map<uint64_t, ServerPlayer *> mPlayersByRuntimeId;
    std::unordered_map<uint64_t, PlayerVisibilityState> mPlayerVisibility;
    std::unordered_map<uint64_t, int64_t> mActorUniqueIdsByRuntimeId;
    std::unordered_set<int64_t> mVehiclesWithPendingPassengers;
    NaturalSpawner mNaturalSpawner;
    std::unordered_map<NetworkIdentifier, PacketRateLimiter, NetworkIdentifier::Hasher> mRateLimiters;
    // the message a player was disconnected with, kept until the connection closes
    std::unordered_map<NetworkIdentifier, std::string, NetworkIdentifier::Hasher> mLeaveReasons;
    // connections not logged in yet, with the tick they are dropped at
    std::unordered_map<NetworkIdentifier, int64_t, NetworkIdentifier::Hasher> mLoginDeadlines;
    ClientProbeTracker mClientProbes;
    std::unordered_map<int64_t, LingeringCloud> mLingeringClouds;
    std::unordered_map<std::string, DynamicPropertyValue> mWorldDynamicProperties;
    Scoreboard mScoreboard;
    std::vector<ScoreChanges> mScoreChanges;
    ScoreTags mScoreTags;
    std::unordered_map<NetworkIdentifier, std::unordered_map<uint32_t, ModalFormCallback>, NetworkIdentifier::Hasher>
            mModalFormCallbacks;
    std::unordered_map<NetworkIdentifier, std::unordered_map<int32_t, DataDrivenScreen>, NetworkIdentifier::Hasher>
            mDataDrivenScreens;
    std::vector<std::unique_ptr<ItemActor>> mItemEntities;
    std::unordered_map<Level *, ChunkAdmission> mChunkAdmissions;
    Profiler mProfiler;
    EventBus mEventBus;
    ScriptEngine mScriptEngine;
    BehaviorPackManager mBehaviorPacks;
    FunctionManager mFunctions;
    std::map<std::pair<int, int>, std::shared_ptr<const SharedPacket>> mSharedLoginPackets;
    ChunkPacketCache mChunkPacketCache;
    std::vector<LoginAwaitingKeys> mLoginsAwaitingKeys;
    // logged in and not in the world yet: when the last join step went through
    std::unordered_map<NetworkIdentifier, std::chrono::steady_clock::time_point, NetworkIdentifier::Hasher>
            mLoginProgress;
    MessageChannels mChannels;
    CommandLists mCommandLists;
};

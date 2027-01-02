#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "Core/Utility/UUID.h"
#include "Protocol/Packet.h"
#include "Protocol/PacketFields.h"
#include "Protocol/Types/StartGameTypes.h"

#include <string>
#include <vector>

class StartGamePacket : public LabelledPacket<StartGamePacket> {
public:
    static const MinecraftPacketIds ID = MinecraftPacketIds::StartGame;

    StartGamePacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "StartGamePacket";
    }

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    FALCON_FIELD(mUniqueActorId, Wire::VarLong)
    int64_t mUniqueActorId;
    FALCON_FIELD(mRuntimeActorId, Wire::UVarLong)
    uint64_t mRuntimeActorId;
    FALCON_FIELD(mPlayerGameType, Wire::VarInt)
    GameType mPlayerGameType;
    FALCON_FIELD(mPlayerPosition, Wire::Vector3f)
    Vector3f mPlayerPosition;
    FALCON_FIELD(mRotation, Wire::Vector2f)
    Vector2f mRotation;

    // level settings
    FALCON_FIELD(mSeed, Wire::LLong)
    int64_t mSeed;
    FALCON_FIELD(mSpawnBiomeType, Wire::LShort)
    SpawnBiomeType mSpawnBiomeType;
    FALCON_FIELD(mCustomBiomeName, Wire::String)
    std::string mCustomBiomeName;
    FALCON_FIELD(mDimensionId, Wire::VarInt)
    int32_t mDimensionId;
    FALCON_FIELD(mGeneratorId, Wire::VarInt)
    int32_t mGeneratorId;
    FALCON_FIELD(mLevelGameType, Wire::VarInt)
    GameType mLevelGameType;
    FALCON_FIELD(mHardcore, Wire::Bool)
    bool mHardcore;
    FALCON_FIELD(mDifficulty, Wire::VarInt)
    int32_t mDifficulty;
    FALCON_FIELD(mDefaultSpawn, Wire::BlockPosition)
    Vector3i mDefaultSpawn;
    FALCON_FIELD(mAchievementsDisabled, Wire::Bool)
    bool mAchievementsDisabled;
    FALCON_FIELD(mEditorWorldType, Wire::VarInt)
    EditorWorldType mEditorWorldType;
    FALCON_FIELD(mCreatedInEditor, Wire::Bool)
    bool mCreatedInEditor;
    FALCON_FIELD(mExportedFromEditor, Wire::Bool)
    bool mExportedFromEditor;
    FALCON_FIELD(mEditorLevelMigrationVersion, Wire::Byte, Since{&ProtocolCapabilities::mStartGameEditorMigration})
    EditorLevelMigrationVersion mEditorLevelMigrationVersion;
    FALCON_FIELD(mDayCycleStopTime, Wire::VarInt)
    int32_t mDayCycleStopTime;
    FALCON_FIELD(mEduEditionOffers, Wire::UVarInt)
    uint32_t mEduEditionOffers;
    FALCON_FIELD(mEduFeaturesEnabled, Wire::Bool)
    bool mEduFeaturesEnabled;
    FALCON_FIELD(mEducationProductionId, Wire::String)
    std::string mEducationProductionId;
    FALCON_FIELD(mRainLevel, Wire::LFloat)
    float mRainLevel;
    FALCON_FIELD(mLightningLevel, Wire::LFloat)
    float mLightningLevel;
    FALCON_FIELD(mPlatformLockedContentConfirmed, Wire::Bool)
    bool mPlatformLockedContentConfirmed;
    FALCON_FIELD(mMultiplayerGame, Wire::Bool)
    bool mMultiplayerGame;
    FALCON_FIELD(mBroadcastingToLan, Wire::Bool)
    bool mBroadcastingToLan;
    FALCON_FIELD(mXblBroadcastMode, Wire::VarInt)
    GamePublishSetting mXblBroadcastMode;
    FALCON_FIELD(mPlatformBroadcastMode, Wire::VarInt)
    GamePublishSetting mPlatformBroadcastMode;
    FALCON_FIELD(mCommandsEnabled, Wire::Bool)
    bool mCommandsEnabled;
    FALCON_FIELD(mTexturePacksRequired, Wire::Bool)
    bool mTexturePacksRequired;
    FALCON_FIELD(mGamerules, Wire::List)
    std::vector<GameRuleData> mGamerules;
    FALCON_FIELD(mExperiments, Wire::Custom, Codec{&Self::_writeExperiments, &Self::_readExperiments})
    std::vector<ExperimentData> mExperiments;
    FALCON_FIELD(mExperimentsPreviouslyToggled, Wire::Bool)
    bool mExperimentsPreviouslyToggled;
    FALCON_FIELD(mBonusChestEnabled, Wire::Bool)
    bool mBonusChestEnabled;
    FALCON_FIELD(mStartingWithMap, Wire::Bool)
    bool mStartingWithMap;
    FALCON_FIELD(mDefaultPlayerPermission, Wire::Byte)
    PlayerPermission mDefaultPlayerPermission;
    FALCON_FIELD(mServerChunkTickRange, Wire::LInt)
    int32_t mServerChunkTickRange;
    FALCON_FIELD(mBehaviorPackLocked, Wire::Bool)
    bool mBehaviorPackLocked;
    FALCON_FIELD(mResourcePackLocked, Wire::Bool)
    bool mResourcePackLocked;
    FALCON_FIELD(mFromLockedWorldTemplate, Wire::Bool)
    bool mFromLockedWorldTemplate;
    FALCON_FIELD(mUsingMsaGamertagsOnly, Wire::Bool)
    bool mUsingMsaGamertagsOnly;
    FALCON_FIELD(mFromWorldTemplate, Wire::Bool)
    bool mFromWorldTemplate;
    FALCON_FIELD(mWorldTemplateOptionLocked, Wire::Bool)
    bool mWorldTemplateOptionLocked;
    FALCON_FIELD(mOnlySpawningV1Villagers, Wire::Bool)
    bool mOnlySpawningV1Villagers;
    FALCON_FIELD(mDisablingPersonas, Wire::Bool)
    bool mDisablingPersonas;
    FALCON_FIELD(mDisablingCustomSkins, Wire::Bool)
    bool mDisablingCustomSkins;
    FALCON_FIELD(mEmoteChatMuted, Wire::Bool)
    bool mEmoteChatMuted;
    FALCON_FIELD(mVanillaVersion, Wire::String)
    std::string mVanillaVersion;
    FALCON_FIELD(mLimitedWorldWidth, Wire::LInt)
    int32_t mLimitedWorldWidth;
    FALCON_FIELD(mLimitedWorldHeight, Wire::LInt)
    int32_t mLimitedWorldHeight;
    FALCON_FIELD(mNetherType, Wire::Bool)
    bool mNetherType;
    FALCON_FIELD(mEduSharedUriResource, Wire::Struct)
    EduSharedUriResource mEduSharedUriResource;
    bool mHasForceExperimentalGameplay;
    FALCON_FIELD(mForceExperimentalGameplay, Wire::Bool, Optional{&Self::mHasForceExperimentalGameplay})
    bool mForceExperimentalGameplay;
    FALCON_FIELD(mChatRestrictionLevel, Wire::Byte)
    ChatRestrictionLevel mChatRestrictionLevel;
    FALCON_FIELD(mDisablingPlayerInteractions, Wire::Bool)
    bool mDisablingPlayerInteractions;
    FALCON_FIELD(mServerEditorConnectionPolicy, Wire::VarInt)
    int32_t mServerEditorConnectionPolicy;
    FALCON_FIELD(mAllowAnonymousBlockDropsInEditorWorlds, Wire::Bool)
    bool mAllowAnonymousBlockDropsInEditorWorlds;

    // level identity
    FALCON_FIELD(mLevelId, Wire::String)
    std::string mLevelId;
    FALCON_FIELD(mLevelName, Wire::String)
    std::string mLevelName;
    FALCON_FIELD(mPremiumWorldTemplateId, Wire::String)
    std::string mPremiumWorldTemplateId;
    FALCON_FIELD(mTrial, Wire::Bool)
    bool mTrial;

    // synced player movement settings
    FALCON_FIELD(mRewindHistorySize, Wire::VarInt)
    int32_t mRewindHistorySize;
    FALCON_FIELD(mServerAuthoritativeBlockBreaking, Wire::Bool)
    bool mServerAuthoritativeBlockBreaking;

    FALCON_FIELD(mCurrentTick, Wire::LLong)
    int64_t mCurrentTick;
    FALCON_FIELD(mEnchantmentSeed, Wire::VarInt)
    int32_t mEnchantmentSeed;
    // item definitions followed this list until v776
    FALCON_FIELD(mBlockProperties, Wire::List)
    std::vector<BlockPropertyData> mBlockProperties;
    FALCON_FIELD(mMultiplayerCorrelationId, Wire::String)
    std::string mMultiplayerCorrelationId;
    FALCON_FIELD(mInventoriesServerAuthoritative, Wire::Bool)
    bool mInventoriesServerAuthoritative;
    FALCON_FIELD(mServerEngine, Wire::String)
    std::string mServerEngine;
    FALCON_FIELD(mPlayerPropertyData, Wire::Nbt)
    Tag mPlayerPropertyData;
    FALCON_FIELD(mBlockRegistryChecksum, Wire::LLong)
    uint64_t mBlockRegistryChecksum;
    FALCON_FIELD(mWorldTemplateId, Wire::Uuid)
    Uuid mWorldTemplateId;
    FALCON_FIELD(mClientSideGenerationEnabled, Wire::Bool)
    bool mClientSideGenerationEnabled;
    FALCON_FIELD(mBlockNetworkIdsHashed, Wire::Bool)
    bool mBlockNetworkIdsHashed;
    FALCON_FIELD(mNetworkPermissions, Wire::Struct)
    NetworkPermissions mNetworkPermissions;

    bool mHasServerConfigurationJoinInfo;
    FALCON_FIELD(mServerConfigurationJoinInfo, Wire::Custom, Optional{&Self::mHasServerConfigurationJoinInfo},
                 Codec{&Self::_writeJoinInfo, &Self::_readJoinInfo})
    ServerConfigurationJoinInfo mServerConfigurationJoinInfo;

    FALCON_FIELD(mServerId, Wire::String)
    std::string mServerId;
    FALCON_FIELD(mScenarioId, Wire::String)
    std::string mScenarioId;
    FALCON_FIELD(mWorldId, Wire::String)
    std::string mWorldId;
    FALCON_FIELD(mOwnerId, Wire::String)
    std::string mOwnerId;

private:
    static void _writeExperiments(BinaryStream &stream, const PacketCodecContext &context,
                                  const std::vector<ExperimentData> &experiments);

    static void _readExperiments(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                 std::vector<ExperimentData> &outExperiments);

    static void _writeJoinInfo(BinaryStream &stream, const PacketCodecContext &context,
                               const ServerConfigurationJoinInfo &joinInfo);

    static void _readJoinInfo(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                              ServerConfigurationJoinInfo &outJoinInfo);
};

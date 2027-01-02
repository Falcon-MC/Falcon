#include "Protocol/Packets/StartGamePacket.h"

#include "Protocol/NetworkPacketHandler.h"

StartGamePacket::StartGamePacket()
        : mUniqueActorId(0), mRuntimeActorId(0), mPlayerGameType(GameType::Survival),
          mSeed(0), mSpawnBiomeType(SpawnBiomeType::Default), mDimensionId(0), mGeneratorId(1),
          mLevelGameType(GameType::Survival), mHardcore(false), mDifficulty(1), mDefaultSpawn(0, 64, 0),
          mAchievementsDisabled(true), mEditorWorldType(EditorWorldType::NonEditor), mCreatedInEditor(false),
          mExportedFromEditor(false), mEditorLevelMigrationVersion(EditorLevelMigrationVersion::Legacy),
          mDayCycleStopTime(0), mEduEditionOffers(0), mEduFeaturesEnabled(false),
          mRainLevel(0.0f), mLightningLevel(0.0f), mPlatformLockedContentConfirmed(false), mMultiplayerGame(true),
          mBroadcastingToLan(true), mXblBroadcastMode(GamePublishSetting::Public),
          mPlatformBroadcastMode(GamePublishSetting::Public), mCommandsEnabled(true), mTexturePacksRequired(false),
          mExperimentsPreviouslyToggled(false), mBonusChestEnabled(false), mStartingWithMap(false),
          mDefaultPlayerPermission(PlayerPermission::Member), mServerChunkTickRange(4), mBehaviorPackLocked(false),
          mResourcePackLocked(false), mFromLockedWorldTemplate(false), mUsingMsaGamertagsOnly(false),
          mFromWorldTemplate(false), mWorldTemplateOptionLocked(false), mOnlySpawningV1Villagers(false),
          mDisablingPersonas(false), mDisablingCustomSkins(false), mEmoteChatMuted(false),
          mLimitedWorldWidth(16), mLimitedWorldHeight(16), mNetherType(false),
          mHasForceExperimentalGameplay(false), mForceExperimentalGameplay(false),
          mChatRestrictionLevel(ChatRestrictionLevel::None), mDisablingPlayerInteractions(false),
          mServerEditorConnectionPolicy(0), mAllowAnonymousBlockDropsInEditorWorlds(false),
          mTrial(false), mRewindHistorySize(0), mServerAuthoritativeBlockBreaking(false), mCurrentTick(0),
          mEnchantmentSeed(0), mInventoriesServerAuthoritative(true), mPlayerPropertyData(Tag::ofCompound()),
          mBlockRegistryChecksum(0), mClientSideGenerationEnabled(false), mBlockNetworkIdsHashed(true),
          mHasServerConfigurationJoinInfo(false) {}

void StartGamePacket::_writeExperiments(BinaryStream &stream, const PacketCodecContext &context,
                                        const std::vector<ExperimentData> &experiments) {
    writeExperiments(stream, experiments);
}

void StartGamePacket::_readExperiments(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                       std::vector<ExperimentData> &outExperiments) {
    readExperiments(stream, outExperiments);
}

void StartGamePacket::_writeJoinInfo(BinaryStream &stream, const PacketCodecContext &context,
                                     const ServerConfigurationJoinInfo &joinInfo) {
    joinInfo.write(stream, context.getCapabilities().mManagedChat);
}

void StartGamePacket::_readJoinInfo(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                    ServerConfigurationJoinInfo &outJoinInfo) {
    outJoinInfo.read(stream, context.getCapabilities().mManagedChat);
}

void StartGamePacket::handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const {
    handler.handle(id, *this);
}

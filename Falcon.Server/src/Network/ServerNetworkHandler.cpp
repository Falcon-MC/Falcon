#include <chrono>
#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "Server/CameraPresetRegistry.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"
#include "World/Level/LevelGen/Structure/JigsawStructures.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/ServerAnimations.h"
#include "Server/Localization.h"
#include "Server/Translatable.h"
#include "Core/Threading/CpuCount.h"


#include "World/Actor/Spawn/SpawnRules.h"
#include "World/Actor/Movement/PlayerMovementRegistry.h"

#include "Scripting/Content/CustomContentRegistry.h"

#include "World/Actor/RideSystem.h"
#include "Core/Math/MathConstants.h"

#include "Server/Commands/Command.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNetworkIdTable.h"
#include "World/Level/Storage/AutoCompaction.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ChunkEncodeAhead.h"
#include "World/Item/ElytraItem.h"
#include "World/Item/TotemItem.h"
#include "Core/Debug/BedrockLog.h"
#include "Network/ConnectionRequest.h"
#include "Network/AuthKeyProvider.h"
#include "Network/TransportFactory.h"
#include "Network/ClientAttestation.h"
#include "Server/ServerTelemetry.h"
#include "Network/NetherNet/NetherNetInstance.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/LoginChainVerifier.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/Handler/SpawnDenyBlocks.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Server/ServerPaths.h"
#include "Protocol/Packets/SubChunkRequestPacket.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/VoxelShapeRegistry.h"
#include "World/Level/Block/Inventory/EnderChestInventoryStore.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packets/DisconnectPacket.h"
#include "Protocol/Packets/GameRulesChangedPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/LoginPacket.h"
#include "Protocol/Packets/NetworkChunkPublisherUpdatePacket.h"
#include "Protocol/Packets/NetworkSettingsPacket.h"
#include "Protocol/Packets/PlayStatusPacket.h"
#include "Protocol/Packets/ClientboundCloseFormPacket.h"
#include "Protocol/Packets/RequestNetworkSettingsPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackStackPacket.h"
#include "Protocol/Packets/ResourcePacksInfoPacket.h"
#include "Protocol/Packets/ResourcePackDataInfoPacket.h"
#include "Protocol/Packets/ResourcePackChunkDataPacket.h"
#include "Protocol/Packets/ResourcePackChunkRequestPacket.h"
#include "Protocol/Packets/ServerboundLoadingScreenPacket.h"
#include "Protocol/Packets/SetLocalPlayerAsInitializedPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/CorrectPlayerMovePredictionPacket.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Protocol/Packets/BiomeDefinitionListPacket.h"
#include "Protocol/Packets/CreativeContentPacket.h"
#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Types/CreativeItemCategory.h"
#include "Protocol/Packets/CommandOutputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "World/Actor/Player/PlayerAbility.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/SetTimePacket.h"
#include "Protocol/Packets/SetCommandsEnabledPacket.h"
#include "Protocol/Packets/SetDifficultyPacket.h"
#include "Protocol/Packets/SetSpawnPositionPacket.h"
#include "Protocol/Packets/AvailableActorIdentifiersPacket.h"
#include "Protocol/Packets/DeathInfoPacket.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/ModalFormRequestPacket.h"
#include "Protocol/Packets/ModalFormResponsePacket.h"
#include "Protocol/Packets/ClientboundDataDrivenUICloseScreenPacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/Packets/SetHealthPacket.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/InventorySlotPacket.h"
#include "World/Level/Block/Components/CreativeContentTable.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/Systems/CommandBlockSystem.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Block/Systems/StructureBlockSystem.h"
#include "World/Level/Block/BedBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ChorusFruitItem.h"
#include "Core/NBT/NbtIo.h"

#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <unordered_set>
#include <fstream>
#include <thread>
#include <utility>
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "Server/PlayerAccess.h"

#include <rtc/global.hpp>

int64_t ServerNetworkHandler::randomSeed() {
    std::random_device device;
    return (int64_t) (((uint64_t) device() << 32) | (uint64_t) device());
}

namespace {
    // a Tag is far larger than the byte it can take on the wire. A shulker box of full bundles stays well under it
    constexpr size_t MAX_NBT_TAGS_PER_PACKET = 128 * 1024;
    // some 40 ms of decoding. A client sends the held item on every use: such a shulker box, 20 times a second, fits
    constexpr size_t MAX_NBT_TAGS_PER_SECOND = 512 * 1024;

    // a Falcon choice, not a game value: the key fetch usually ends well under it
    const std::chrono::seconds LOGIN_KEY_WAIT(5);

    // Falcon choices too: a logged-in client can stay silent for minutes while it applies its packs or loads
    // the world, so only a much longer silence is a stalled join
    const std::chrono::seconds SPAWN_TIMEOUT(300);
    const std::chrono::seconds LOGIN_SWEEP_INTERVAL(1);

    // the game's WebRTC never aborts SCTP over retransmissions (ICE consent checks, timers capped at 3 s);
    // libdatachannel aborts after 5 retransmits (~6 s locally): drops a client stalled under load
    void configureNetherNetSctp() {
        rtc::SctpSettings settings;
        settings.maxRetransmitAttempts = 60;
        settings.maxRetransmitTimeout = std::chrono::milliseconds(3000);
        rtc::SetSctpSettings(settings);
    }

    class JsonValidator {
    public:
        explicit JsonValidator(const std::string &value) : mValue(value) {}

        bool parse() {
            skipWhitespace();
            if (!parseValue())
                return false;
            skipWhitespace();
            return mPosition == mValue.size();
        }

    private:
        void skipWhitespace() {
            while (mPosition < mValue.size() && std::isspace((unsigned char) mValue[mPosition]))
                ++mPosition;
        }

        bool parseValue() {
            skipWhitespace();
            if (mPosition >= mValue.size())
                return false;

            switch (mValue[mPosition]) {
                case '{':
                case '[': {
                    if (mDepth >= MAX_DEPTH)
                        return false;
                    ++mDepth;
                    const bool valid = mValue[mPosition] == '{' ? parseObject() : parseArray();
                    --mDepth;
                    return valid;
                }
                case '"':
                    return parseString();
                case 't':
                    return parseLiteral("true");
                case 'f':
                    return parseLiteral("false");
                case 'n':
                    return parseLiteral("null");
                default:
                    return parseNumber();
            }
        }

        bool parseObject() {
            ++mPosition;
            skipWhitespace();
            if (mPosition < mValue.size() && mValue[mPosition] == '}') {
                ++mPosition;
                return true;
            }

            while (mPosition < mValue.size()) {
                if (!parseString())
                    return false;
                skipWhitespace();
                if (mPosition >= mValue.size() || mValue[mPosition++] != ':')
                    return false;
                if (!parseValue())
                    return false;
                skipWhitespace();
                if (mPosition >= mValue.size())
                    return false;
                if (mValue[mPosition] == '}') {
                    ++mPosition;
                    return true;
                }
                if (mValue[mPosition++] != ',')
                    return false;
                skipWhitespace();
            }
            return false;
        }

        bool parseArray() {
            ++mPosition;
            skipWhitespace();
            if (mPosition < mValue.size() && mValue[mPosition] == ']') {
                ++mPosition;
                return true;
            }

            while (mPosition < mValue.size()) {
                if (!parseValue())
                    return false;
                skipWhitespace();
                if (mPosition >= mValue.size())
                    return false;
                if (mValue[mPosition] == ']') {
                    ++mPosition;
                    return true;
                }
                if (mValue[mPosition++] != ',')
                    return false;
                skipWhitespace();
            }
            return false;
        }

        bool parseString() {
            if (mPosition >= mValue.size() || mValue[mPosition++] != '"')
                return false;
            while (mPosition < mValue.size()) {
                const unsigned char character = (unsigned char) mValue[mPosition++];
                if (character == '"')
                    return true;
                if (character < 0x20)
                    return false;
                if (character != '\\')
                    continue;
                if (mPosition >= mValue.size())
                    return false;
                const char escape = mValue[mPosition++];
                if (escape == 'u') {
                    if (mPosition + 4 > mValue.size())
                        return false;
                    for (size_t index = 0; index < 4; ++index) {
                        if (!std::isxdigit((unsigned char) mValue[mPosition++]))
                            return false;
                    }
                } else if (escape != '"' && escape != '\\' && escape != '/' && escape != 'b' && escape != 'f'
                           && escape != 'n' && escape != 'r' && escape != 't') {
                    return false;
                }
            }
            return false;
        }

        bool parseLiteral(const char *literal) {
            const size_t length = std::strlen(literal);
            if (mValue.compare(mPosition, length, literal) != 0)
                return false;
            mPosition += length;
            return true;
        }

        bool parseNumber() {
            const size_t start = mPosition;
            if (mPosition < mValue.size() && mValue[mPosition] == '-')
                ++mPosition;
            if (mPosition >= mValue.size())
                return false;
            if (mValue[mPosition] == '0') {
                ++mPosition;
            } else {
                if (mValue[mPosition] < '1' || mValue[mPosition] > '9')
                    return false;
                while (mPosition < mValue.size() && std::isdigit((unsigned char) mValue[mPosition]))
                    ++mPosition;
            }
            if (mPosition < mValue.size() && mValue[mPosition] == '.') {
                ++mPosition;
                const size_t fractionStart = mPosition;
                while (mPosition < mValue.size() && std::isdigit((unsigned char) mValue[mPosition]))
                    ++mPosition;
                if (fractionStart == mPosition)
                    return false;
            }
            if (mPosition < mValue.size() && (mValue[mPosition] == 'e' || mValue[mPosition] == 'E')) {
                ++mPosition;
                if (mPosition < mValue.size() && (mValue[mPosition] == '+' || mValue[mPosition] == '-'))
                    ++mPosition;
                const size_t exponentStart = mPosition;
                while (mPosition < mValue.size() && std::isdigit((unsigned char) mValue[mPosition]))
                    ++mPosition;
                if (exponentStart == mPosition)
                    return false;
            }
            return start != mPosition;
        }

        static constexpr int MAX_DEPTH = 64;

        const std::string &mValue;
        size_t mPosition = 0;
        int mDepth = 0;
    };

    // width * height * 4 bytes, or no image at all
    bool isValidSkinImage(const SkinImageData &image) {
        if (image.mWidth == 0 && image.mHeight == 0)
            return image.mData.empty();
        if (image.mWidth <= 0 || image.mHeight <= 0)
            return false;
        return image.mData.size() == (size_t) image.mWidth * (size_t) image.mHeight * 4;
    }

    // the cape and the animations are relayed to every player like the skin: each image must be the
    // size its header announces, which the packet itself then bounds
    bool isValidSkinExtras(const SerializedSkin &skin) {
        if (!isValidSkinImage(skin.mCapeData))
            return false;
        for (const SkinAnimationData &animation: skin.mAnimations) {
            if (!isValidSkinImage(animation.mImage))
                return false;
        }
        return true;
    }

    // Falcon's own bounds: a skin is stored, sent to every player and to every later join. the size leaves
    // room for a 512x512 image and its geometry
    const size_t MAX_SKIN_BYTES = 2 * 1024 * 1024;
    const size_t MAX_SKIN_ANIMATIONS = 16;
    const size_t MAX_PERSONA_PIECES = 64;
    const size_t MAX_PERSONA_TINTS = 64;

    bool isValidSkin(const SerializedSkin &skin) {
        if (!isValidSkinExtras(skin))
            return false;
        if (skin.mSkinData.mWidth <= 0 || skin.mSkinData.mHeight <= 0)
            return skin.mPersona && !skin.mPersonaPieces.empty();
        if (skin.mSkinData.mWidth > 128 || skin.mSkinData.mHeight > 128)
            return false;

        const size_t expectedSize = (size_t) skin.mSkinData.mWidth * (size_t) skin.mSkinData.mHeight * 4;
        return skin.mSkinData.mData.size() == expectedSize;
    }

    void normalizeSkin(SerializedSkin &skin) {
        if (skin.mGeometryData.empty())
            skin.mGeometryData = "{}";
        if (skin.mGeometryDataEngineVersion.empty())
            skin.mGeometryDataEngineVersion = "0.0.0";
        if (skin.mSkinResourcePatch.empty())
            skin.mSkinResourcePatch = "{\"geometry\":{\"default\":\"geometry.humanoid.custom\"}}";
        if (skin.mFullSkinId.empty())
            skin.mFullSkinId = skin.mSkinId;
    }
}

bool ServerNetworkHandler::isSkinWithinLimits(const SerializedSkin &skin) {
    if (skin.mAnimations.size() > MAX_SKIN_ANIMATIONS || skin.mPersonaPieces.size() > MAX_PERSONA_PIECES
        || skin.mTintColors.size() > MAX_PERSONA_TINTS)
        return false;

    size_t bytes = skin.mSkinData.mData.size() + skin.mCapeData.mData.size() + skin.mSkinId.size()
                   + skin.mFullSkinId.size() + skin.mCapeId.size() + skin.mSkinResourcePatch.size()
                   + skin.mGeometryData.size() + skin.mGeometryDataEngineVersion.size()
                   + skin.mAnimationData.size() + skin.mProfileHash.size();
    for (const SkinAnimationData &animation: skin.mAnimations)
        bytes += animation.mImage.mData.size();
    for (const PersonaPieceData &piece: skin.mPersonaPieces)
        bytes += piece.mId.size() + piece.mProductId.size();
    for (const PersonaPieceTintData &tint: skin.mTintColors)
        bytes += tint.mType.size();
    return bytes <= MAX_SKIN_BYTES;
}

void ServerNetworkHandler::boundSkin(SerializedSkin &skin) {
    // a login is not refused over its cosmetics: an image that lies about its size is dropped
    if (!isValidSkinImage(skin.mCapeData))
        skin.mCapeData = SkinImageData();
    skin.mAnimations.erase(
            std::remove_if(skin.mAnimations.begin(), skin.mAnimations.end(),
                           [](const SkinAnimationData &animation) { return !isValidSkinImage(animation.mImage); }),
            skin.mAnimations.end());

    if (skin.mAnimations.size() > MAX_SKIN_ANIMATIONS)
        skin.mAnimations.resize(MAX_SKIN_ANIMATIONS);
    if (skin.mPersonaPieces.size() > MAX_PERSONA_PIECES)
        skin.mPersonaPieces.resize(MAX_PERSONA_PIECES);
    if (skin.mTintColors.size() > MAX_PERSONA_TINTS)
        skin.mTintColors.resize(MAX_PERSONA_TINTS);

    if (!isSkinWithinLimits(skin)) {
        skin.mCapeData = SkinImageData();
        skin.mAnimations.clear();
    }
    // the skin itself lies about its size, or is still too heavy without its extras: the plain default look
    if (isValidSkinImage(skin.mSkinData) && isSkinWithinLimits(skin))
        return;
    skin.mSkinData.mWidth = 64;
    skin.mSkinData.mHeight = 64;
    skin.mSkinData.mData.assign(64 * 64 * 4, (char) 0xff);
    skin.mGeometryData.clear();
    skin.mAnimationData.clear();
    skin.mSkinResourcePatch.clear();
    normalizeSkin(skin);
}

ServerNetworkHandler::State::State(ServerNetworkHandler &owner)
        : mCodecContext(mBlockDefinitions, mItemDefinitions), mPlayerData(ServerPaths::file("players")),
          mOps(ServerPaths::file("ops.txt")), mAllowList(ServerPaths::file("allowlist.json")),
          mBanList(ServerPaths::file("banned-players.json")), mIpBanList(ServerPaths::file("banned-ips.json")),
          mMuteList(owner, ServerPaths::file("muted-players.json")), mChannels(owner),
          mCommandLists(owner) {}

MuteList &ServerNetworkHandler::getMuteList() {
    return mState->mMuteList;
}

ServerNetworkHandler::ServerNetworkHandler(const std::string &serverName, const std::string &subName, int maxPlayers,
                                           TransportLayer transport)
        : mMaxPlayers(maxPlayers), mIsListening(false), mNextRuntimeId(1), mState(std::make_unique<State>(*this)),
          mBlockDefinitions(mState->mBlockDefinitions), mItemDefinitions(mState->mItemDefinitions),
          mCodecContext(mState->mCodecContext), mProtocolContexts(mState->mProtocolContexts),
          mProperties(mState->mProperties), mScriptGameRules(mState->mScriptGameRules), mWorlds(mState->mWorlds),
          mBiomes(mState->mBiomes), mCreativeGroups(mState->mCreativeGroups), mCreativeItems(mState->mCreativeItems),
          mCachedCraftingData(mState->mCachedCraftingData), mRecipeOutputs(mState->mRecipeOutputs),
          mVanillaRecipeIds(mState->mVanillaRecipeIds), mRecipeUnlockIndex(mState->mRecipeUnlockIndex),
          mStonecutterRecipeIndices(mState->mStonecutterRecipeIndices), mPlayerData(mState->mPlayerData),
          mOps(mState->mOps), mAllowList(mState->mAllowList), mBanList(mState->mBanList),
          mIpBanList(mState->mIpBanList), mResourcePacks(mState->mResourcePacks), mCommands(mState->mCommands),
          mPlayers(mState->mPlayers), mPlayerMovementRegistry(mState->mPlayerMovementRegistry),
          mActors(mState->mActors), mActorIndex(mState->mActorIndex), mPlayerIndex(mState->mPlayerIndex),
          mPlayersByRuntimeId(mState->mPlayersByRuntimeId), mPlayerVisibility(mState->mPlayerVisibility),
          mActorUniqueIdsByRuntimeId(mState->mActorUniqueIdsByRuntimeId),
          mVehiclesWithPendingPassengers(mState->mVehiclesWithPendingPassengers),
          mNaturalSpawner(mState->mNaturalSpawner), mRateLimiters(mState->mRateLimiters),
          mLeaveReasons(mState->mLeaveReasons), mLoginDeadlines(mState->mLoginDeadlines),
          mClientProbes(mState->mClientProbes), mLingeringClouds(mState->mLingeringClouds),
          mWorldDynamicProperties(mState->mWorldDynamicProperties), mScoreboard(mState->mScoreboard),
          mModalFormCallbacks(mState->mModalFormCallbacks), mDataDrivenScreens(mState->mDataDrivenScreens),
          mItemEntities(mState->mItemEntities), mChunkAdmissions(mState->mChunkAdmissions),
          mProfiler(mState->mProfiler), mEventBus(mState->mEventBus), mScriptEngine(mState->mScriptEngine),
          mBehaviorPacks(mState->mBehaviorPacks), mFunctions(mState->mFunctions),
          mSharedLoginPackets(mState->mSharedLoginPackets), mChunkPacketCache(mState->mChunkPacketCache),
          mLoginsAwaitingKeys(mState->mLoginsAwaitingKeys), mLoginProgress(mState->mLoginProgress),
          mChannels(mState->mChannels), mCommandLists(mState->mCommandLists) {
    mPlayerMovementRegistry = std::make_unique<PlayerMovementRegistry>();
    _reserveSimulatedSpawns();
    mWorlds.add("Bedrock level", DEFAULT_VIEW_DISTANCE, 0);

    configureNetherNetSctp();
    std::unique_ptr<Connector> netherNet = TransportFactory::createConnector(transport, *this, true);

    if (netherNet != nullptr) {
        mNetherNetInstance = dynamic_cast<NetherNetInstance *>(netherNet.get());

        mNetworkHandler.reset(new NetworkHandler(std::move(netherNet)));
        mNetworkHandler->setProfiler(&mProfiler);
        mNetworkHandler->addListener(this);
        mNetworkHandler->setContextResolver([this](const NetworkIdentifier &id) { return &getCodecContext(id); });
    }

    mAnnouncement.mServerName = serverName;
    mAnnouncement.mSubName = subName;
    mAnnouncement.mGameMode = "Survival";
    mAnnouncement.mServerAvailability = 1;
    mAnnouncement.mMaxPlayers = maxPlayers;

    _registerCommands();
    _bindScoreboard();

    _loadResourcePacks();
    _registerVanillaDefinitions();
    _validateServerboundPackets();

    AuthKeyProvider::getInstance().start();
    mPluginManager = std::make_unique<PluginManager>(*this);
    mFunctions.setPermissions(&mPluginManager->getPermissions());
}

Level &ServerNetworkHandler::getLevel() {
    return mWorlds.getDefault().getOverworld();
}

World &ServerNetworkHandler::getWorldOf(const Level *level) {
    return level == nullptr ? mWorlds.getDefault() : getWorldOf(*level);
}

const std::vector<BehaviorPack> &ServerNetworkHandler::getBehaviorPacks() const {
    return mBehaviorPacks.getPacks();
}

std::shared_ptr<const SharedPacket> &ServerNetworkHandler::getSharedLoginPacket(SharedLoginPacket kind, int protocol) {
    return mSharedLoginPackets[std::make_pair((int) kind, protocol)];
}

PlayerMovementRegistry &ServerNetworkHandler::getPlayerMovementRegistry() {
    return *mPlayerMovementRegistry;
}

void ServerNetworkHandler::erasePlayer(const NetworkIdentifier &id) {
    const auto player = mPlayers.find(id);
    if (player != mPlayers.end()) {
        BlockActionHandler::invalidateViewerBatch();
        _clearPlayerVisiblePlayers(player->second);
        const uint64_t runtimeId = player->second.getRuntimeId();
        for (ServerPlayer *viewer: player->second.getViewers()) {
            if (viewer != nullptr)
                viewer->getVisiblePlayers().erase(runtimeId);
        }
        player->second.clearViewers();
        mPlayerVisibility.erase(runtimeId);
        mPlayerMovementRegistry->remove(runtimeId);
        // out of the index now: a walk in progress would visit a freed player
        mPlayersByRuntimeId.erase(runtimeId);
        mState->mMiddlewares.forget(runtimeId);
        for (auto &bucket: mPlayerIndex) {
            std::vector<ServerPlayer *> &players = bucket.second;
            players.erase(std::remove(players.begin(), players.end(), &player->second), players.end());
        }
        if (mNetworkHandler != nullptr)
            mNetworkHandler->setSessionCodecContext(id, nullptr);
        mChannels.forgetPlayer(player->second);
        mCommandLists.forgetPlayer(player->second);
        mPlayers.erase(player);
    }
}

const std::vector<ServerPlayer *> *ServerNetworkHandler::_indexedPlayers(int32_t chunkX, int32_t chunkZ) const {
    const auto bucket = mPlayerIndex.find(_actorIndexKey(chunkX, chunkZ));
    return bucket == mPlayerIndex.end() ? nullptr : &bucket->second;
}

const std::vector<ServerActor *> *ServerNetworkHandler::_indexedActors(int32_t chunkX, int32_t chunkZ) const {
    const auto bucket = mActorIndex.find(_actorIndexKey(chunkX, chunkZ));
    return bucket == mActorIndex.end() ? nullptr : &bucket->second;
}

void ServerNetworkHandler::_refreshPlayerIndex() {
    // a join between two ticks shows as one player more than the index holds
    if (!mPlayerIndexDirty && mPlayersByRuntimeId.size() == mPlayers.size())
        return;

    mPlayerIndexDirty = false;
    for (auto it = mPlayerIndex.begin(); it != mPlayerIndex.end();) {
        if (it->second.empty()) {
            it = mPlayerIndex.erase(it);
            continue;
        }
        it->second.clear();
        ++it;
    }

    // movement changes the chunk buckets much more often than the runtime ids
    bool rebuildIds = mPlayersByRuntimeId.size() != mPlayers.size();
    mPlayerIndexBoundsChanged = false;
    mPlayerIndexWidestBox = 0.0f;
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        player.mSpatialIndexDirty = &mPlayerIndexBoundsChanged;
        mPlayerIndexWidestBox = std::max(mPlayerIndexWidestBox, player.getBodyWidth() * 0.5f);
        const Vector3f position = player.getPosition();
        mPlayerIndex[_actorIndexKey((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4)]
                .push_back(&player);
        if (!rebuildIds) {
            const auto found = mPlayersByRuntimeId.find(player.getRuntimeId());
            rebuildIds = found == mPlayersByRuntimeId.end() || found->second != &player;
        }
    }

    if (rebuildIds) {
        mPlayersByRuntimeId.clear();
        for (auto &entry: mPlayers)
            mPlayersByRuntimeId[entry.second.getRuntimeId()] = &entry.second;
    }
}

ServerPlayer *ServerNetworkHandler::getPlayerByRuntimeId(uint64_t runtimeId) {
    if (mPlayerIndexWalks == 0)
        _refreshPlayerIndex();
    const auto found = mPlayersByRuntimeId.find(runtimeId);
    return found == mPlayersByRuntimeId.end() ? nullptr : found->second;
}

unsigned short ServerNetworkHandler::getBoundPort() const {
    return mNetherNetInstance != nullptr ? mNetherNetInstance->getBoundPort() : 0;
}

bool ServerNetworkHandler::isSignalingSecure() const {
    return mNetherNetInstance != nullptr && mNetherNetInstance->isSignalingSecure();
}

unsigned short ServerNetworkHandler::getExtraSignalingPort() const {
    return mNetherNetInstance != nullptr ? mNetherNetInstance->getExtraSignalingPort() : 0;
}

int ServerNetworkHandler::_getServerViewDistance() const {
    return std::max(mProperties.getViewDistance(), MIN_VIEW_DISTANCE);
}

size_t ServerNetworkHandler::_getChunkWorkerThreadCount() const {
    int configured = mProperties.getMaxThreads();

    if (configured <= 0) {
        const unsigned cores = CpuCount::usable();
        configured = (int) (cores > 3 ? cores - 2 : 1);
    }

    if (configured < 1)
        configured = 1;

    return (size_t) configured;
}

void ServerNetworkHandler::_registerVanillaDefinitions() {
    LoginHandler::registerVanillaDefinitions(*this);
}

ServerNetworkHandler::~ServerNetworkHandler() {
    try {
        stopServerListening();
    } catch (...) {
        if (mNetworkHandler != nullptr)
            mNetworkHandler->disconnect();
    }

    if (mNetworkHandler != nullptr)
        mNetworkHandler->removeListener(this);
}

void ServerNetworkHandler::setMotd(const std::string &serverName, const std::string &subName) {
    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    mAnnouncement.mServerName = serverName;
    mAnnouncement.mSubName = subName;
}

std::string ServerNetworkHandler::getMotd() const {
    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    return mAnnouncement.mServerName;
}

void ServerNetworkHandler::setProtocolVersion(int protocolVersion, const std::string &gameVersion) {
    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    mAnnouncement.mProtocolVersion = protocolVersion;
    mAnnouncement.mGameVersion = gameVersion;
}

void ServerNetworkHandler::_loadResourcePacks() {
    mResourcePacks.loadFromDirectory(ServerPaths::file("resource_packs"));
    mResourcePacks.loadBundledAddonsFrom(ServerPaths::file("behavior_packs"));
    mResourcePacks.loadCdnConfig(ServerPaths::file("cdn_config.json"));
}

void ServerNetworkHandler::setProperties(const PropertiesSettings &properties) {
    mProperties = properties;
    // the packs were read before the settings came; those of plugins come after both
    if (mProperties.getEncryptAllResourcePacks()) {
        mResourcePacks.encryptAll(ServerPaths::file("resource_pack_keys"));
        _loadResourcePacks();
    }
    mRedstoneEnabled = properties.getEnableRedstone();
    mMobAiEnabled = properties.getEnableMobAi();
    _updateDiscoveryProperties();
    mPlayerIdleTimeoutTicks = (int64_t) mProperties.getPlayerIdleTimeout() * TICKS_PER_MINUTE;

    // encryption is what proves a client holds the key in its token: without it a login seen once replays
    if (mProperties.getOnlineMode() && !mProperties.getNetworkEncryption())
        LOG_WARN(LogAreaID::Server, "online-mode is on but network-encryption is off: a login captured elsewhere "
                                    "can be replayed here. Turn network-encryption back on");

    if (mNetherNetInstance != nullptr) {
        mNetherNetInstance->setUnofficialClientsAllowed(mProperties.getAllowUnofficialClients());
        mNetherNetInstance->setAnonymousLanClientsAllowed(mProperties.getAllowLanWithoutIdentity());
        mNetherNetInstance->setLanVisible(mProperties.getEnableLanVisibility());
        // the verdict comes back later, see the tick: the connection is not held for it
        mNetherNetInstance->setNegotiationFailureObserver([](int errorCode, int clientCheck) {
            if (clientCheck != 0)
                ServerTelemetry::getInstance().countFailure(ServerTelemetry::FailureStage::OfferCheck, clientCheck);
            else
                ServerTelemetry::getInstance().countFailure(ServerTelemetry::FailureStage::Offer, errorCode);
        });
        mNetherNetInstance->setConnectionObserver(
                [](const nethernet::Connection &connection) { ClientAttestation::getInstance().inspect(connection); });
        mNetherNetInstance->setServerDataProvider([this]() {
            nethernet::ServerData data;
            {
                std::lock_guard<std::mutex> lock(mAnnouncementMutex);
                data.mServerName = mAnnouncement.mServerName;
                data.mPlayerCount = mAnnouncement.mCurrentPlayers;
                data.mMaxPlayerCount = mAnnouncement.mMaxPlayers;
                data.mProtocol = mAnnouncement.mProtocolVersion;
                data.mGameVersion = mAnnouncement.mGameVersion;
                data.mLevelName = mDiscoveryProperties.mLevelName;
                data.mGameType = (int32_t) mDiscoveryProperties.mGameType;
                data.mAcceptsOnlineAuth = mDiscoveryProperties.mOnlineMode;
                data.mAcceptsSelfSignedAuth = !mDiscoveryProperties.mOnlineMode;
            }
            return data;
        });

        const std::string certificate = mProperties.getSignalingCertificate();
        const std::string privateKey = mProperties.getSignalingPrivateKey();
        const bool certificatePair = !certificate.empty() && !privateKey.empty();
        if (certificate.empty() != privateKey.empty())
            LOG_WARN(LogAreaID::Server, "signaling-certificate and signaling-private-key go together, both are "
                                        "ignored");
        if (certificatePair)
            mNetherNetInstance->setTlsCertificate(ServerPaths::file(certificate), ServerPaths::file(privateKey));
        else
            mNetherNetInstance->setTlsCertificate(std::string(), std::string());
        mNetherNetInstance->setExtraSignalingPort(mProperties.getSignalingExtraPort());

        const std::string acmeDomain = acme::normalizeDomain(mProperties.getSignalingAcmeDomain());
        const std::string acmeDirectory = mProperties.getSignalingAcmeDirectory();
        acme::ChallengeType challenge = acme::ChallengeType::TlsAlpn01;
        acme::parseChallengeType(mProperties.getSignalingAcmeChallenge(), challenge);
        mNetherNetInstance->disableAcme();
        if (acmeDomain.empty() || certificatePair) {
            if (!acmeDomain.empty())
                LOG_WARN(LogAreaID::Server, "signaling-certificate is set, signaling-acme-domain is ignored");
        } else if (!acme::isDomain(acmeDomain)) {
            LOG_WARN(LogAreaID::Server, "signaling-acme-domain must be a public domain name such as "
                                        "play.example.org, ACME is off");
        } else if (acmeDirectory.rfind("https://", 0) != 0) {
            LOG_WARN(LogAreaID::Server, "signaling-acme-directory must be an https:// URL, ACME is off");
        } else {
            acme::ManagerSettings acmeSettings;
            acmeSettings.mClient.mDirectoryUrl = acmeDirectory;
            acmeSettings.mClient.mDomain = acmeDomain;
            acmeSettings.mClient.mEmail = mProperties.getSignalingAcmeEmail();
            acmeSettings.mClient.mChallenge = challenge;
            acmeSettings.mStorageDirectory = ServerPaths::file("certificates");
            mNetherNetInstance->enableAcme(acmeSettings);
        }
    }

    const int64_t levelSeed = properties.getLevelSeed().empty()
                                      ? randomSeed()
                                      : OverworldGenerator::parseSeed(properties.getLevelSeed());

    for (World *world: mWorlds.getWorlds())
        mWorlds.remove(world->getId());
    mStartingWorlds.clear();
    mDeferredWorlds.clear();
    mPacksRegistered = false;
    mBehaviorPacks.discover(ServerPaths::file("behavior_packs"));
    _validatePackDependencies();
    JigsawStructures::packStructures().loadPacks(mBehaviorPacks.getPacks());
    BiomeChunkGenDataRegistry::loadPacks(mBehaviorPacks.getPacks());
    mBiomes = BiomeRegistry();
    OverworldRulePlacer::loadPacks(mBehaviorPacks.getPacks());
    EntityDefinitions::loadPacks(mBehaviorPacks.getPacks());
    ServerAnimations::loadPacks(mBehaviorPacks.getPacks());
    _openWorld(properties.getLevelName(), levelSeed, true);
    loadScoreboard();

    for (const std::string &name: properties.getAutoloadWorlds()) {
        if (mWorlds.find(name) != nullptr || !WorldManager::isValidName(name))
            continue;
        const std::string generator = WorldManager::getStoredGenerator(name);
        if (generator.empty() || GeneratorRegistry::contains(generator))
            _openWorld(name, randomSeed(), true);
        else
            mDeferredWorlds.push_back(name);
    }

    _logPackStack();

    switch (properties.getGameType()) {
        case GameType::Creative:
            mAnnouncement.mGameMode = "Creative";
            break;
        case GameType::Adventure:
            mAnnouncement.mGameMode = "Adventure";
            break;
        default:
            mAnnouncement.mGameMode = "Survival";
            break;
    }

    mAnnouncement.mServerAvailability = 1;
}

void ServerNetworkHandler::_logPackStack() const {
    const std::vector<ResourcePack> &packs = mResourcePacks.getPacks();

    if (packs.empty()) {
        LOG_INFO(LogAreaID::Server, "Pack Stack - None");
        return;
    }

    std::string names;
    for (const ResourcePack &pack: packs) {
        if (!names.empty())
            names += ", ";

        names += pack.mName;
    }

    LOG_INFO(LogAreaID::Server, "Pack Stack - %s", names.c_str());
}

bool ServerNetworkHandler::startServerListening(const ConnectionDefinition &definition) {
    if (mIsListening)
        return false;

    if (mNetworkHandler == nullptr) {
        LOG_ERROR(LogAreaID::Network, "No transport was created, cannot start listening");
        return false;
    }

    if (mPluginsEnabled)
        mPluginManager->loadAll(ServerPaths::file("plugins"));
    CustomContentRegistry::getInstance().freeze();
    mPluginManager->enableAll();
    CustomContentRegistry::getInstance().freezeItems();
    _openDeferredWorlds();

    if (!mNetworkHandler->host(definition)) {
        LOG_ERROR(LogAreaID::Network, "Failed to bind UDP port %u", definition.mPort);
        mPluginManager->disableAll();
        return false;
    }

    mBehaviorPacks.discover(ServerPaths::file("behavior_packs"));
    _validatePackDependencies();
    Localization::getInstance().loadPackTexts(mBehaviorPacks.getPacks());
    CameraPresetRegistry::load(mBehaviorPacks.getPacks());
    for (const BehaviorPack &pack: mBehaviorPacks.getPacks())
        SpawnRules::addPack(pack.mPath);

    mMaxPlayers = definition.mMaxNumPlayers;
    {
        std::lock_guard<std::mutex> lock(mAnnouncementMutex);
        mAnnouncement.mMaxPlayers = mMaxPlayers;
    }
    mIsListening = true;

    // the startup worlds already exist when plugins register their listeners
    for (const auto &[id, created]: std::exchange(mStartingWorlds, {})) {
        if (World *world = mWorlds.find(id))
            _dispatchWorldOpen(*world, created);
    }

    _updatePlayerCounts();
    mNetworkHandler->startIoThread();
    _loadScripts();
    // a chunk read before the packs loses their blocks and items
    _queueSpawnWarmup();
    mPluginManager->dispatchServerState(FALCON_EVENT_SERVER_STARTED);
    return true;
}

void ServerNetworkHandler::_validatePackDependencies() {
    for (;;) {
        std::vector<std::string> available = mResourcePacks.getLoadedUuids();
        const std::vector<std::string> behaviorUuids = mBehaviorPacks.getLoadedUuids();
        available.insert(available.end(), behaviorUuids.begin(), behaviorUuids.end());

        const size_t removed = mResourcePacks.pruneUnsatisfied(available) + mBehaviorPacks.pruneUnsatisfied(available);
        if (removed == 0)
            break;
    }
}

void ServerNetworkHandler::_attachTickingAreas() {
    mPacksRegistered = true;
    for (World *world: mWorlds.getWorlds())
        world->attachTickingAreas();
}

void ServerNetworkHandler::_loadScripts() {
    if (!mScriptEngine.isReady()) {
        _attachTickingAreas();
        return;
    }

    mScriptEngine.bindHost(*this);

    CustomContentRegistry::getInstance().setUpcomingCreatorFeatures(
            getLevel().hasExperiment("upcoming_creator_features"));
    CustomContentRegistry::getInstance().setVoxelShapes(getLevel().hasExperiment(VoxelShapeRegistry::EXPERIMENT));
    CustomContentRegistry::getInstance().load(mBehaviorPacks, mItemDefinitions, mBlockDefinitions);
    _attachTickingAreas();
    mCreativeItems.clear();
    mCreativeSourceIndices.clear();
    mCreativeGroups.clear();

    loadWorldDynamicProperties();

    mScriptEngine.loadPacks(mBehaviorPacks.getPacks());
    mScriptEngine.startup();
    // after the startup: a function may run a command a script registered there
    mFunctions.load(mBehaviorPacks.getPacks(), mCommands);
}

int ServerNetworkHandler::getCommandChainLimit() {
    return getLevel().getGameRules().getInt("maxcommandchainlength");
}

void ServerNetworkHandler::stopServerListening() {
    if (!mIsListening)
        return;

    // set first: after an exception mid-shutdown the destructor won't retry it
    mIsListening = false;
    struct DisconnectOnExit {
        NetworkHandler *handler;
        ~DisconnectOnExit() {
            try {
                handler->disconnect();
            } catch (...) {
            }
        }
    } disconnectOnExit{mNetworkHandler.get()};

    std::exception_ptr error;
    const auto finish = [&error](const std::function<void()> &step) {
        try {
            step();
        } catch (...) {
            if (!error)
                error = std::current_exception();
        }
    };
    finish([this]() { mScriptEngine.shutdown(); });
    finish([this]() { mPluginManager->dispatchServerState(FALCON_EVENT_SERVER_STOPPING); });
    // native listeners are still enabled, and onDisable changes belong to the final checkpoint
    finish([this]() { _notifyWorldSave(); });
    // the chunk workers read the plugin block registries: nothing may be generated while the plugins go. The
    // players and the worlds are still there for what a plugin does in onDisable
    finish([this]() {
        for (Level *level: getLevels())
            level->finishGeneration();
    });
    finish([this]() { mPluginManager->disableAll(); });

    finish([this]() {
        for (auto &entry: mPlayers) {
            ServerPlayer &player = entry.second;
            // return the cursor, crafting grids and workstation contents before capturing either side
            if (player.isSpawned() && !player.isSimulated() && !player.getName().empty())
                InventoryHandler::resetInventory(*this, player);
        }
        _saveCheckpoint({}, true);
    });
    if (!mPlayers.empty()) {
        for (auto &entry: mPlayers) {
            finish([this, &entry]() {
                _disconnect(entry.first, DisconnectReason::Shutdown, "disconnectionScreen.disconnected");
            });
        }

        mPlayers.clear();
        mPlayerIndex.clear();
        mPlayersByRuntimeId.clear();
        finish([this]() { mNetworkHandler->runEvents(); });
    }

    _updatePlayerCounts();
    finish([this]() { saveScoreboard(true); });

    for (World *world: mWorlds.getWorlds()) {
        LOG_INFO(LogAreaID::Server, "Saving level %s", world->getName().c_str());
        AutoCompaction::untrack(world->getOverworld());
        finish([world]() { world->close(); });
    }

    finish([]() { AuthKeyProvider::getInstance().stop(); });
    finish([this]() { mNetworkHandler->disconnect(); });

    LOG_INFO(LogAreaID::Server, "Server stopped.");
    if (error)
        std::rethrow_exception(error);
}

namespace {
    const std::chrono::milliseconds LATE_TICK_SPACING{55};
}

void ServerNetworkHandler::tick(bool paused) {
    // past its slot: the housekeeping of the next tick gives way
    const std::chrono::steady_clock::time_point tickStarted = std::chrono::steady_clock::now();
    mLastTickLate = tickStarted - mTickStarted > LATE_TICK_SPACING;
    mTickStarted = tickStarted;
    mSimulationPaused = paused;
    if (!mIsListening)
        return;
    getSaveJournal().finish(false);
    _saveDepartedPlayers();
    _resumeHeldLogins();

    if (!paused) {
        mProfiler.beginTick(mCurrentTick + 1, tickStarted);
        mProfiler.beginSection(ProfilerSection::TickPreparation);
    }
    _retryLoginsAwaitingKeys();
    _expireStalledLogins();
    mState->mMiddlewares.expire();
    ++mChunkStreamTick;
    if (mChunkStreamTick % CHUNK_PACKET_EXPIRY_INTERVAL == 0)
        mChunkPacketCache.expire(mChunkStreamTick);
    _updateJoinBurst();
    for (World *world: mWorlds.getWorlds())
        world->getTickingAreas().retryPendingLoads(*world);
    if (paused) {
        mNetworkHandler->runEvents();
        std::vector<std::string> commands;
        {
            std::lock_guard<std::mutex> lock(mConsoleQueueMutex);
            while (!mConsoleQueue.empty()) {
                commands.push_back(std::move(mConsoleQueue.front()));
                mConsoleQueue.pop();
            }
        }
        for (const std::string &command: commands)
            executeConsoleCommand(command);
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(mMainThreadTaskMutex);
            tasks.swap(mMainThreadTasks);
        }
        for (const auto &task: tasks)
            task();
        for (Level *level: getLevels()) {
            level->drainCompletedChunks();
            level->processGeneratedChanges();
            const std::vector<int64_t> repopulated = level->consumeRepopulatedChunks();
            if (repopulated.empty())
                continue;
            for (auto &entry: mPlayers) {
                ServerPlayer &player = entry.second;
                if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || !player.isIn(*level))
                    continue;
                for (const int64_t hash: repopulated)
                    ChunkStreamHandler::invalidateChunk(player, hash);
            }
        }
        _admitPlayerChunks();
        for (auto &entry: mPlayers) {
            ServerPlayer &player = entry.second;
            if (player.getLoginState() >= ServerPlayer::LoginState::StartGameSent && player.hasChunkPosition()) {
                _sendChunks(player);
                _checkTerrainReady(player);
            }
            player.getAcknowledgements().flush(*this, entry.first);
        }
        flushScoreChanges();
        _updatePlayerCounts();
        return;
    }

    const std::chrono::steady_clock::time_point tickStart = std::chrono::steady_clock::now();

    mTickStartSamples.push_back(tickStart);
    if (mTickStartSamples.size() > TICK_SAMPLE_COUNT)
        mTickStartSamples.pop_front();

    mCurrentTick++;
    for (World *world: mWorlds.getWorlds())
        world->getOverworld().tickTime();
    _tickSleep();

    const int autoSaveInterval = mProperties.getAutoSaveInterval();
    if (mAutoSaveEnabled && autoSaveInterval > 0 && mCurrentTick % autoSaveInterval == 0 && mAutoSaveDueTick < 0)
        mAutoSaveDueTick = mCurrentTick;
    // a write in a stalled database holds the tick until a compaction ends, seconds under heavy generation: the
    // save waits for it to catch up, and for the save before it, a minute at most
    static const int64_t AUTO_SAVE_STALL_WAIT_TICKS = 1200;
    if (mAutoSaveDueTick >= 0
        && ((!_isStorageWriteStalled() && !getSaveJournal().isWriting())
            || mCurrentTick - mAutoSaveDueTick >= AUTO_SAVE_STALL_WAIT_TICKS)) {
        mAutoSaveDueTick = -1;
        autoSave();
    }
    // chunk generation and saving copy whole chunks: freed memory piles up even without unloads
    if (mCurrentTick % HEAP_RELEASE_INTERVAL_TICKS == 0)
        Level::releaseFreedHeap();
    mProfiler.endSection(ProfilerSection::TickPreparation);

    mProfiler.beginSection(ProfilerSection::Weather);
    // the dimension ticks its weather before it darkens the sky
    tickWeather();
    for (World *world: mWorlds.getWorlds()) {
        for (Level *level: world->getLevels())
            level->updateSkyLightSubtracted();
    }
    mProfiler.endSection(ProfilerSection::Weather);

    mProfiler.beginSection(ProfilerSection::ConsoleCommands);
    {
        std::vector<std::string> commandLines;
        {
            std::lock_guard<std::mutex> lock(mConsoleQueueMutex);
            while (!mConsoleQueue.empty()) {
                commandLines.push_back(std::move(mConsoleQueue.front()));
                mConsoleQueue.pop();
            }
        }

        for (const std::string &commandLine: commandLines)
            executeConsoleCommand(commandLine);
    }

    {
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(mMainThreadTaskMutex);
            tasks.swap(mMainThreadTasks);
        }

        for (const std::function<void()> &task: tasks)
            task();
    }
    mProfiler.endSection(ProfilerSection::ConsoleCommands);

    mProfiler.beginSection(ProfilerSection::Plugins);
    mPluginManager->tick();
    EventSignal<ServerTickAfterEvent> &serverTick = mEventBus.after().mServerTick;
    if (serverTick.hasSubscribers()) {
        ServerTickAfterEvent tickEvent((uint64_t) mCurrentTick);
        serverTick.emit(tickEvent);
    }
    mCommandLists.tick();

    mProfiler.endSection(ProfilerSection::Plugins);

    mProfiler.beginSection(ProfilerSection::NetworkEvents);
    {
        const BlockActionHandler::ViewerBatch viewerBatch(*this);
        mNetworkHandler->cork();
        mNetworkHandler->runEvents();
        mNetworkHandler->uncork();
    }
    mProfiler.endSection(ProfilerSection::NetworkEvents);

    mProfiler.beginSection(ProfilerSection::OverworldMaintenance);
    _removeSimulatedPlayers();
    _reserveSimulatedSpawns();
    mPlayerIndexDirty = true;

    for (World *world: mWorlds.getWorlds())
        _tickOverworld(*world);
    _tickSpawnWarmup();
    _tickJoinWarmups();
    mProfiler.endSection(ProfilerSection::OverworldMaintenance);

    if (!mChunkEncodeAheadMade) {
        mChunkEncodeAheadMade = true;
        // chunks sent section by section are not encoded whole
        if (mProperties.getChunkEncodeThreads() > 0 && !mProperties.getSubChunkRequestsEnabled()) {
            try {
                mChunkEncodeAhead =
                        std::make_unique<ChunkEncodeAhead>((unsigned) mProperties.getChunkEncodeThreads());
            } catch (const std::exception &error) {
                LOG_WARN(LogAreaID::Server, "chunk-encode-threads: the threads could not start (%s); chunks are "
                                            "encoded at their sends",
                         error.what());
            }
        }
    }
    mProfiler.beginSection(ProfilerSection::ChunkStreaming);
    _admitPlayerChunks();
    mProfiler.endSection(ProfilerSection::ChunkStreaming);

    // after the world tick: the chunks it finished are among this tick's sends, which stay in the players' tick
    if (mChunkEncodeAhead != nullptr) {
        mProfiler.beginSection(ProfilerSection::ChunkStreaming);
        mChunkEncodeAhead->start(*this);
        mChunkEncodeAhead->finish(*this);
        mProfiler.endSection(ProfilerSection::ChunkStreaming);
    }

    mProfiler.beginSection(ProfilerSection::Players);
    mPlayerMovementCatchup.clear();
    {
        const BlockActionHandler::ViewerBatch viewerBatch(*this);
        mNetworkHandler->cork();
        for (auto &entry: mPlayers) {
            // a player's queued input runs here, past the guard its packet went through: an error it raises
            // ends that session, not the server
            try {
                if (entry.second.isSimulated())
                    _tickSimulatedPlayer(entry.second);
                _tickPlayer(entry.second);
            } catch (const std::exception &exception) {
                LOG_ERROR(LogAreaID::Network, "Unhandled exception while ticking %s: %s",
                          entry.second.getName().c_str(), exception.what());
                entry.second.getMovementInputs().clearPending();
                _disconnect(entry.first, DisconnectReason::Unknown, "disconnectionScreen.internalError.cantConnect");
            }
        }
        mNetworkHandler->uncork();
    }
    mProfiler.endSection(ProfilerSection::Players);

    mProfiler.beginSection(ProfilerSection::BlockActors);
    for (Level *level: getLevels())
        level->getBlockActors().tick(*this);
    mProfiler.endSection(ProfilerSection::BlockActors);

    mProfiler.beginSection(ProfilerSection::ItemActors);
    mPlayerIndexDirty = true;
    mNetworkHandler->cork();
    ItemActorHandler::tickItemActors(*this);
    mNetworkHandler->uncork();
    mProfiler.endSection(ProfilerSection::ItemActors);

    mProfiler.beginSection(ProfilerSection::ActorTick);
    tickActors();
    runQueuedActorCommands();
    mProfiler.endSection(ProfilerSection::ActorTick);

    const bool catchup = !mPlayerMovementCatchup.empty();
    const auto broadcastPlayerMoves = [this] {
        for (auto &entry: mPlayers) {
            entry.second.getPredictedKnockback().tick(*this, entry.second);
            broadcastPlayerMove(entry.second);
        }
    };
    mProfiler.beginSection(ProfilerSection::Visibility);
    mNetworkHandler->cork();
    updateActorVisibility();
    updatePlayerVisibility();
    if (!catchup)
        broadcastPlayerMoves();
    mNetworkHandler->uncork();
    mProfiler.endSection(ProfilerSection::Visibility);

    for (World *world: mWorlds.getWorlds()) {
        mProfiler.beginSection(ProfilerSection::ChunkUnloads);
        _processChunkUnloads(world->getOverworld());
        mProfiler.endSection(ProfilerSection::ChunkUnloads);
        mProfiler.beginSection(ProfilerSection::OtherDimensions);
        _tickDimension(*world, world->getLevel(DimensionType::Nether));
        _tickDimension(*world, world->getLevel(DimensionType::TheEnd));
        for (Level *level: world->getLevels()) {
            if (Dimension::isCustom(level->getDimensionType()))
                _tickDimension(*world, *level);
        }
        mProfiler.endSection(ProfilerSection::OtherDimensions);
    }

    const std::vector<Level *> levels = getLevels();

    mProfiler.beginSection(ProfilerSection::Redstone);
    for (Level *level: levels) {
        PistonSystem::tick(*this, *level);
        RedstoneSystem::tickCircuit(*this, *level);
        level->tickBlockUpdates();
        RedstoneSystem::tick(*this, *level);
        CommandBlockSystem::tickCommandBlocks(*this, *level);
        getWorldOf(*level).getStructureBlocks().tick(*this, *level);
    }
    mProfiler.endSection(ProfilerSection::Redstone);

    for (Level *level: levels) {
        mProfiler.beginSection(ProfilerSection::Fire);
        FireSystem::tick(*this, *level);
        mProfiler.endSection(ProfilerSection::Fire);
        mProfiler.beginSection(ProfilerSection::RandomTicks);
        RandomTickSystem::tick(*this, *level);
        mProfiler.endSection(ProfilerSection::RandomTicks);
        mProfiler.beginSection(ProfilerSection::Precipitation);
        PrecipitationSystem::tick(*this, *level);
        mProfiler.endSection(ProfilerSection::Precipitation);
    }

    if (mProperties.getEnableNaturalSpawning()) {
        mProfiler.beginSection(ProfilerSection::NaturalSpawning);
        for (Level *level: levels)
            mNaturalSpawner.tick(*this, *level);
        mProfiler.endSection(ProfilerSection::NaturalSpawning);
    }

    mProfiler.beginSection(ProfilerSection::Scripts);
    if (!mFunctions.getTickFunctions().empty()) {
        // pack content: game director level, never the console's
        ServerCommandOrigin server(this, CommandPermission::GameDirectors);
        mFunctions.tick(server, mCommands, getCommandChainLimit());
    }

    mNetworkHandler->cork();
    mScriptEngine.tick(mCurrentTick);
    mNetworkHandler->uncork();
    mProfiler.endSection(ProfilerSection::Scripts);

    mProfiler.beginSection(ProfilerSection::Announcement);
    _updatePlayerCounts();
    mProfiler.endSection(ProfilerSection::Announcement);

    mProfiler.beginSection(ProfilerSection::ClientMaintenance);
    std::vector<NetworkIdentifier> lateLogins;
    for (auto it = mLoginDeadlines.begin(); it != mLoginDeadlines.end();) {
        const ServerPlayer *waiting = _getPlayer(it->first);
        if (waiting != nullptr && !waiting->getName().empty()) {
            it = mLoginDeadlines.erase(it);
        } else if (mCurrentTick >= it->second) {
            lateLogins.push_back(it->first);
            it = mLoginDeadlines.erase(it);
        } else {
            ++it;
        }
    }
    for (const NetworkIdentifier &late: lateLogins)
        _disconnect(late, DisconnectReason::Timeout, "disconnectionScreen.timeout");

    std::vector<std::pair<NetworkIdentifier, std::string>> timedOut;
    std::vector<NetworkIdentifier> idle;
    std::vector<std::pair<NetworkIdentifier, int>> unanswered;
    const bool unofficialClientsAllowed = mProperties.getAllowUnofficialClients();
    for (auto &entry: mPlayers) {
        if (mLeaveReasons.contains(entry.first))
            continue;
        // no client to probe, time out or idle
        if (entry.second.isSimulated()) {
            entry.second.getAcknowledgements().acknowledgeAll();
            continue;
        }
        const int failedCheck = unofficialClientsAllowed ? 0 : mClientProbes.tick(*this, entry.second, mCurrentTick);
        if (failedCheck != 0)
            unanswered.emplace_back(entry.first, failedCheck);
        if (!unofficialClientsAllowed) {
            _inspectSession(entry.second);
            _inspectJoin(entry.second);
        }
        entry.second.getAcknowledgements().flush(*this, entry.first);
        if (entry.second.getAcknowledgements().hasTimedOut(mCurrentTick))
            timedOut.emplace_back(entry.first, entry.second.localize("falcon.disconnect.timedOut"));
        else if (mPlayerIdleTimeoutTicks > 0 && entry.second.isSpawned()
                 && mCurrentTick - entry.second.getLastActiveTick() >= mPlayerIdleTimeoutTicks)
            idle.push_back(entry.first);
    }
    for (const auto &entry: timedOut)
        _disconnect(entry.first, DisconnectReason::Timeout, entry.second);
    for (const NetworkIdentifier &entry: idle)
        _disconnect(entry, DisconnectReason::KickedForIdle, IDLE_MESSAGE);
    for (const auto &entry: unanswered) {
        const ServerPlayer *refused = _getPlayer(entry.first);
        ServerTelemetry::getInstance().countCheck(entry.second);
        ServerTelemetry::getInstance().countRefusal(entry.second, refused != nullptr ? refused->getBuildPlatform() : 0);
        _rejectBadPacket(entry.first, "client check " + std::to_string(entry.second));
    }

    if (!unofficialClientsAllowed) {
        // a second or so: the verdict often comes back before the login that names the platform
        static const int64_t REMOVAL_WAIT_TICKS = 40;
        // one code for every removal: the service no longer says which rule
        static const int REMOVAL_CHECK = 101;

        for (const NetworkIdentifier &id: ClientAttestation::getInstance().takeRemovals())
            mPendingRemovals.push_back({id, REMOVAL_CHECK, mCurrentTick + REMOVAL_WAIT_TICKS});

        for (size_t index = 0; index < mPendingRemovals.size();) {
            const PendingRemoval removal = mPendingRemovals[index];
            const ServerPlayer *refused = _getPlayer(removal.mId);
            const bool named = refused != nullptr && refused->getLoggedInTick() != 0;
            if (!named && mCurrentTick < removal.mDeadline) {
                index++;
                continue;
            }

            mPendingRemovals.erase(mPendingRemovals.begin() + (long) index);
            ServerTelemetry::getInstance().countCheck(removal.mCheck);
            ServerTelemetry::getInstance().countRefusal(removal.mCheck, named ? refused->getBuildPlatform() : 0);
            _rejectBadPacket(removal.mId, "client check " + std::to_string(removal.mCheck));
        }
    }

    mNetworkHandler->cork();
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            entry.second.getInventoryManager().flushOpenContainer();
    }
    flushScoreChanges();
    updateScoreTags();
    mNetworkHandler->uncork();

    mProfiler.endSection(ProfilerSection::ClientMaintenance);

    if (catchup) {
        mProfiler.beginSection(ProfilerSection::Players);
        _tickPlayerMovementCatchup();
        mProfiler.endSection(ProfilerSection::Players);

        mProfiler.beginSection(ProfilerSection::Visibility);
        mNetworkHandler->cork();
        broadcastPlayerMoves();
        mNetworkHandler->uncork();
        mProfiler.endSection(ProfilerSection::Visibility);
    }

    mProfiler.beginSection(ProfilerSection::TickAccounting);
    uint32_t loadedChunks = 0;
    uint32_t pendingChunkTasks = 0;
    uint32_t fluidsProcessed = 0;
    uint32_t fluidsScheduled = 0;
    for (World *world: mWorlds.getWorlds()) {
        Level &overworld = world->getOverworld();
        const ChunkWorker *chunkWorker = overworld.getChunkWorker();
        loadedChunks += (uint32_t) overworld.getLoadedChunkCount();
        pendingChunkTasks += chunkWorker == nullptr ? 0 : (uint32_t) chunkWorker->getPendingTaskCount();
        fluidsProcessed += (uint32_t) overworld.getLastFluidProcessedCount();
        fluidsScheduled += (uint32_t) overworld.getScheduledFluidCount();
    }
    ServerTelemetry::getInstance().setPlayers((int) mPlayers.size());
    mProfiler.endSection(ProfilerSection::TickAccounting);
    mProfiler.endTick((uint32_t) mPlayers.size(), loadedChunks, pendingChunkTasks, fluidsProcessed, fluidsScheduled);

    const std::chrono::steady_clock::time_point tickEnd = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(tickEnd - tickStart).count();
    if (mPerformanceWarning.onTick(tickEnd - tickStart, tickEnd, mProperties.getServerPerformanceWarningThresholdMs(),
                                   mProperties.getServerPerformanceWarningCooldownMinutes()))
        broadcastTranslation(ServerPerformanceWarning::MESSAGE, {});

    ServerTelemetry::getInstance().recordTick(elapsedMs);
    mTickDurationSamples.push_back(elapsedMs);
    if (mTickDurationSamples.size() > TICK_SAMPLE_COUNT)
        mTickDurationSamples.pop_front();
}

void ServerNetworkHandler::_updateJoinBurst() {
    // bounded in time: clients stalling before their spawn must not slow the others for good
    size_t joining = 0;
    for (const auto &entry: mPlayers) {
        const ServerPlayer &player = entry.second;
        if (player.getLoginState() >= ServerPlayer::LoginState::LoggedIn && !player.hasSpawnChunksReady()
            && mCurrentTick - player.getLoggedInTick() < JOIN_BURST_TICKS)
            ++joining;
    }
    mJoinBurst = joining >= ChunkStreamHandler::JOIN_BURST_PLAYERS;
}

void ServerNetworkHandler::_admitPlayerChunks() {
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || !player.hasChunkPosition())
            continue;
        const ChunkStreamState &stream = player.getChunkStreamState();
        if (stream.mSendQueue.empty() && stream.mWaitingForLoad.empty())
            continue;

        ChunkStreamHandler::admitQueuedChunks(*this, player, 0);
        if (!stream.mSendQueue.empty())
            mChunkAdmissions[&getLevelFor(player)].mPlayers.push_back(&player);
    }

    for (auto it = mChunkAdmissions.begin(); it != mChunkAdmissions.end();) {
        auto &[level, turn] = *it;
        auto &players = turn.mPlayers;
        if (players.empty()) {
            it = mChunkAdmissions.erase(it);
            continue;
        }
        ++it;

        std::sort(players.begin(), players.end(), [](const ServerPlayer *a, const ServerPlayer *b) {
            return a->getRuntimeId() < b->getRuntimeId();
        });
        auto start = std::lower_bound(players.begin(), players.end(), turn.mNextPlayer,
                                      [](const ServerPlayer *player, uint64_t id) {
                                          return player->getRuntimeId() < id;
                                      });
        if (start == players.end())
            start = players.begin();

        // Keep nearby requests together for terrain and decoration reuse. A full worker queue
        // pauses the turn; it cannot reset that player's allowance or skip the next player.
        size_t index = (size_t) (start - players.begin());
        // only reserve one slot every other tick so a long turn cannot delay a player's first chunk
        if ((mChunkStreamTick & 1) == 0 && level->canRequestChunk()) {
            for (size_t offset = 0; offset < players.size(); ++offset) {
                ServerPlayer &player = *players[(index + offset) % players.size()];
                const ChunkStreamState &stream = player.getChunkStreamState();
                if (player.hasSpawnChunksReady() && stream.mDestinationPriorityUntil <= mChunkStreamTick)
                    continue;
                if (!player.getSentChunks().empty() || !stream.mWaitingForLoad.empty() || !stream.mReadyToSend.empty())
                    continue;
                if (ChunkStreamHandler::admitQueuedChunks(*this, player, 1) != 0)
                    break;
            }
        }

        const unsigned batch = players.size() == 1 ? CHUNK_REQUEST_BATCH : 48;
        unsigned remaining = (*start)->getRuntimeId() == turn.mNextPlayer && turn.mRemaining != 0
                                     ? std::min(batch, turn.mRemaining)
                                     : batch;
        for (size_t visited = 0; visited < players.size() && level->canRequestChunk(); ++visited) {
            ServerPlayer &player = *players[index];
            remaining -= ChunkStreamHandler::admitQueuedChunks(*this, player, remaining);
            if (remaining != 0 && !level->canRequestChunk() && !player.getChunkStreamState().mSendQueue.empty())
                break;

            index = (index + 1) % players.size();
            remaining = batch;
        }
        turn.mNextPlayer = players[index]->getRuntimeId();
        turn.mRemaining = remaining;
        players.clear();
    }
}

void ServerNetworkHandler::_queueSpawnWarmup() {
    const Vector3i spawn = mWorlds.getDefault().getOverworld().getSpawnPosition();
    const int32_t centerX = spawn.x >> 4;
    const int32_t centerZ = spawn.z >> 4;

    std::vector<std::pair<int32_t, int64_t>> chunks;
    for (int32_t dx = -SPAWN_WARMUP_RADIUS; dx <= SPAWN_WARMUP_RADIUS; ++dx) {
        for (int32_t dz = -SPAWN_WARMUP_RADIUS; dz <= SPAWN_WARMUP_RADIUS; ++dz) {
            const int32_t distance = dx * dx + dz * dz;
            if (distance <= SPAWN_WARMUP_RADIUS * SPAWN_WARMUP_RADIUS)
                chunks.emplace_back(distance, ChunkStreamHandler::packChunk(centerX + dx, centerZ + dz));
        }
    }

    // nearest first: generation backpressure admits a few per tick
    std::sort(chunks.begin(), chunks.end());
    mSpawnWarmup.clear();
    for (const auto &chunk: chunks)
        mSpawnWarmup.push_back(chunk.second);
}

void ServerNetworkHandler::_tickSpawnWarmup() {
    if (mSpawnWarmup.empty())
        return;

    Level &level = mWorlds.getDefault().getOverworld();
    std::vector<int64_t> pending;
    for (const int64_t hash: mSpawnWarmup) {
        const int32_t chunkX = ChunkStreamHandler::unpackChunkX(hash);
        const int32_t chunkZ = ChunkStreamHandler::unpackChunkZ(hash);
        if (level.isChunkPopulated(chunkX, chunkZ))
            continue;

        level.requestChunkAsync(chunkX, chunkZ);
        pending.push_back(hash);
    }
    mSpawnWarmup.swap(pending);
}

void ServerNetworkHandler::_queueJoinWarmup(const ServerPlayer &player) {
    // a client generating its own chunks is sent almost none
    if (mProperties.getClientSideChunkGenerationEnabled())
        return;

    // where _loadPlayerData will put the player
    World *world = &mWorlds.getDefault();
    DimensionType dimension = DimensionType::Overworld;
    const Vector3i spawn = world->getOverworld().getSpawnPosition();
    Vector3f position((float) spawn.x, (float) spawn.y, (float) spawn.z);
    float yaw = 0.0f;
    flushDepartedPlayer(player);
    Tag data;
    if (mPlayerData.loadPlayerData(player.getName(), player.getXuid(), data)) {
        // a dead player goes back to its bed or anchor, found when it respawns
        if (data.getFloat("Health", 1.0f) <= 0.0f)
            return;

        World *saved = mWorlds.find(data.getString(ServerPlayer::TAG_LEVEL, std::string()));
        const DimensionType savedDimension = Dimension::fromId(data.getInt("DimensionId", 0));
        const Tag *place = data.get("Pos");
        const Tag *rotation = data.get("Rotation");
        if (saved != nullptr) {
            world = saved;
            const Vector3i savedSpawn = world->getOverworld().getSpawnPosition();
            position = Vector3f((float) savedSpawn.x, (float) savedSpawn.y, (float) savedSpawn.z);
            if (data.getLong(PlayerDataProvider::TAG_LEVEL_SEED, saved->getSeed()) == saved->getSeed()
                && saved->hasLevel(savedDimension) && place != nullptr && place->isList()
                && place->getList().size() == 3) {
                dimension = savedDimension;
                position = Vector3f(place->getList()[0].asFloat(), 0.0f, place->getList()[2].asFloat());
            }
        }
        if (rotation != nullptr && rotation->isList() && rotation->getList().size() > 1)
            yaw = rotation->getList()[1].asFloat();
    }
    // the world border; a number that is not one fails too
    constexpr float FARTHEST = 30000000.0f;
    if (!(std::abs(position.x) <= FARTHEST) || !(std::abs(position.z) <= FARTHEST) || !std::isfinite(yaw))
        return;

    const Level &level = world->getLevel(dimension);
    JoinWarmup warmup;
    warmup.mPlayer = player.getNetworkIdentifier();
    warmup.mWorldId = world->getId();
    warmup.mDimension = dimension;
    warmup.mChunkX = (int32_t) std::floor(position.x) >> 4;
    warmup.mChunkZ = (int32_t) std::floor(position.z) >> 4;
    warmup.mChunks = ChunkStreamHandler::spawnChunks(warmup.mChunkX, warmup.mChunkZ, yaw, level.getViewDistance());
    mJoinWarmups.push_back(std::move(warmup));
    _tickJoinWarmups();
}

void ServerNetworkHandler::_tickJoinWarmups() {
    for (auto it = mJoinWarmups.begin(); it != mJoinWarmups.end();) {
        // from StartGame on, the player's own stream asks for them
        const ServerPlayer *player = _getPlayer(it->mPlayer);
        World *world = mWorlds.find(it->mWorldId);
        if (player == nullptr || player->getLoginState() >= ServerPlayer::LoginState::StartGameSent || world == nullptr
            || !world->hasLevel(it->mDimension)) {
            it = mJoinWarmups.erase(it);
            continue;
        }

        Level &level = world->getLevel(it->mDimension);
        std::vector<int64_t> pending;
        for (const int64_t hash: it->mChunks) {
            const int32_t chunkX = ChunkStreamHandler::unpackChunkX(hash);
            const int32_t chunkZ = ChunkStreamHandler::unpackChunkZ(hash);
            if (level.isChunkPopulated(chunkX, chunkZ))
                continue;

            const int32_t distanceX = chunkX - it->mChunkX;
            const int32_t distanceZ = chunkZ - it->mChunkZ;
            if (!level.isChunkRequested(chunkX, chunkZ) && level.canRequestAhead())
                level.requestChunkAsync(chunkX, chunkZ, distanceX * distanceX + distanceZ * distanceZ);
            pending.push_back(hash);
        }
        it->mChunks.swap(pending);
        it = it->mChunks.empty() ? mJoinWarmups.erase(it) : it + 1;
    }
}

void ServerNetworkHandler::pumpLoginEvents() {
    if (!mIsListening || mNetworkHandler == nullptr)
        return;

    // a client asks for its chunks, then says it is ready: each would wait for the next tick. Corked like a tick,
    // the spawn sends every actor around
    mNetworkHandler->cork();
    mNetworkHandler->runEventsFor([this](const NetworkIdentifier &id) {
        const ServerPlayer *player = _getPlayer(id);
        return player == nullptr || player->getLoginState() < ServerPlayer::LoginState::Spawned;
    });
    mNetworkHandler->uncork();
}

void ServerNetworkHandler::_updatePlayerCounts() {
    // a named player has passed authentication but may still be loading the world
    int authenticated = 0;
    int spawned = 0;
    for (const auto &[id, player]: mPlayers) {
        if (player.isSimulated() || player.getName().empty())
            continue;
        ++authenticated;
        if (player.isSpawned() && !mLeaveReasons.contains(id))
            ++spawned;
    }
    mAuthenticatedConnections.store(authenticated);

    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    mAnnouncement.mCurrentPlayers = spawned;
}

void ServerNetworkHandler::_updateDiscoveryProperties() {
    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    mDiscoveryProperties.mLevelName = mProperties.getLevelName();
    mDiscoveryProperties.mGameType = mProperties.getGameType();
    mDiscoveryProperties.mOnlineMode = mProperties.getOnlineMode();
}

bool ServerNetworkHandler::onValidateIncomingConnection(const NetworkIdentifier &id) {
    (void) id;
    // called on the transport thread: atomics only. connections cost memory before they log in, and a
    // peer can open them without an account
    static const int MAX_UNAUTHENTICATED_CONNECTIONS = 256;
    const int waiting = (int) mNetworkHandler->getConnectionCount() - mAuthenticatedConnections.load();
    return waiting < MAX_UNAUTHENTICATED_CONNECTIONS;
}

bool ServerNetworkHandler::isServerFull(const NetworkIdentifier &joining) const {
    int loggedIn = 0;
    for (const auto &entry: mPlayers) {
        if (entry.first == joining)
            continue;

        // one still waiting has its place: many held at once would all get in
        if (entry.second.getLoginState() >= ServerPlayer::LoginState::Authenticated)
            loggedIn++;
    }

    return loggedIn >= mMaxPlayers;
}

void ServerNetworkHandler::onNewIncomingConnection(const NetworkIdentifier &id, uint16_t mtuSize) {
    LOG_INFO(LogAreaID::Network, "Player connected: %s", id.toString().c_str());

    // the game asks for the network settings as soon as it is connected
    static const int64_t FIRST_PACKET_DEADLINE_TICKS = TICKS_PER_MINUTE / 6;
    mLoginDeadlines[id] = mCurrentTick + FIRST_PACKET_DEADLINE_TICKS;

    EventSignal<ConnectionOpenBeforeEvent> &connectionOpen = mEventBus.before().mConnectionOpen;
    if (connectionOpen.hasSubscribers()) {
        ConnectionOpenBeforeEvent open(id, mtuSize);
        connectionOpen.emit(open);
        if (open.isCancelled()) {
            LOG_INFO(LogAreaID::Network, "Connection from %s was refused by a plugin", id.getAddress().c_str());
            mNetworkHandler->closeConnection(id);
        }
    }
}

void ServerNetworkHandler::extendLoginDeadline(const NetworkIdentifier &id) {
    // a minute: the game logs in within seconds, a first fetch of the auth keys can hold a login longer
    static const int64_t LOGIN_DEADLINE_TICKS = TICKS_PER_MINUTE;
    if (const auto deadline = mLoginDeadlines.find(id); deadline != mLoginDeadlines.end())
        deadline->second = mCurrentTick + LOGIN_DEADLINE_TICKS;
}

void ServerNetworkHandler::_noteLoginProgress(const NetworkIdentifier &id) {
    mLoginProgress[id] = std::chrono::steady_clock::now();
}

void ServerNetworkHandler::_expireStalledLogins() {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (mLoginProgress.empty() || now < mNextLoginSweep)
        return;
    mNextLoginSweep = now + LOGIN_SWEEP_INTERVAL;

    std::vector<NetworkIdentifier> stalled;
    for (auto it = mLoginProgress.begin(); it != mLoginProgress.end();) {
        const ServerPlayer *player = _getPlayer(it->first);
        if (player == nullptr || player->isSpawned()) {
            it = mLoginProgress.erase(it);
            continue;
        }
        // a script holding the join decides how long it takes
        if (now - it->second > SPAWN_TIMEOUT && !mLeaveReasons.contains(it->first)
            && !mScriptEngine.isHoldingJoin(it->first))
            stalled.push_back(it->first);
        ++it;
    }

    for (const NetworkIdentifier &id: stalled) {
        LOG_INFO(LogAreaID::Network, "Closing %s: the join did not go on", id.getAddress().c_str());
        mLoginProgress.erase(id);
        if (const ServerPlayer *player = _getPlayer(id); player != nullptr)
            _disconnect(id, DisconnectReason::Timeout, player->localize("falcon.disconnect.timedOut"));
    }
}

void ServerNetworkHandler::onConnectionClosed(const NetworkIdentifier &id, DisconnectFailReason reason,
                                              const std::string &message) {
    try {
        _closeSession(id, reason, message);
    } catch (const std::exception &exception) {
        // a leave that fails halfway still ends: the session must not outlive its connection
        LOG_ERROR(LogAreaID::Network, "Error while closing the session of %s: %s", id.getAddress().c_str(),
                  exception.what());
        mModalFormCallbacks.erase(id);
        mDataDrivenScreens.erase(id);
        erasePlayer(id);
    }
}

void ServerNetworkHandler::_closeSession(const NetworkIdentifier &id, DisconnectFailReason reason,
                                         const std::string &message) {
    mRateLimiters.erase(id);
    mGamePacketLimiters.erase(id);
    mLoginDeadlines.erase(id);
    mLoginProgress.erase(id);
    mClientProbes.forget(id);
    std::string leaveReason = message.empty() ? std::string("Client disconnect") : message;
    if (const auto kicked = mLeaveReasons.find(id); kicked != mLeaveReasons.end()) {
        if (!kicked->second.empty())
            leaveReason = kicked->second;
        mLeaveReasons.erase(kicked);
    }
    for (size_t index = 0; index < mPendingRemovals.size();) {
        if (mPendingRemovals[index].mId == id)
            mPendingRemovals.erase(mPendingRemovals.begin() + (long) index);
        else
            index++;
    }
    // a reconnect from the same address and port must not log in with this login
    for (auto it = mLoginsAwaitingKeys.begin(); it != mLoginsAwaitingKeys.end();) {
        if (it->mId == id)
            it = mLoginsAwaitingKeys.erase(it);
        else
            ++it;
    }
    mScriptEngine.forgetPlayerJoins(id);

    ServerPlayer *player = _getPlayer(id);
    World *playerWorld = player != nullptr ? &getWorldFor(*player) : nullptr;
    const std::string playerName = player != nullptr && !player->getName().empty() ? player->getName() : id.toString();
    if (player != nullptr && !player->getName().empty()) {
        if (player->isSpawned())
            mScriptEngine.beforePlayerLeave(*player);
        stopSleep(*player);
        if (player->isRiding()) {
            const int64_t vehicleId = player->getVehicleId();
            RideSystem::dismount(*this, *player, false);
            // the vehicle is saved with the riders to come back: the player finds its seat again when it returns
            ServerActor *vehicle = player->isSpawned() && !player->isSimulated() ? getActor(vehicleId) : nullptr;
            if (vehicle != nullptr) {
                vehicle->getPendingPassengers().push_back(player->getUniqueId());
                mVehiclesWithPendingPassengers.insert(vehicleId);
            }
        }
        RideSystem::ejectAll(*this, *player);
        if (player->isSpawned()) {
            // viewer counts, open lids, comparator and close events: nothing else closes them now
            player->getInventoryManager().closeAllWindows();
            InventoryHandler::resetInventory(*this, *player);
        }
        if (player->isSpawned()) {
            PlayerLeaveMessageBeforeEvent leaveMessage(*player, "§e" + player->getName() + " left the game",
                                                       leaveReason);
            mEventBus.before().mPlayerLeaveMessage.emit(leaveMessage);
            if (leaveMessage.mDefault)
                broadcastTranslation("multiplayer.player.left", {player->getName()});
            else if (!leaveMessage.mMessage.empty())
                broadcastSystemMessage(leaveMessage.mMessage);
            // the despawn goes out first: the client drops a player entry it no longer sees
            despawnPlayerForViewers(*player);
            _removeFromPlayerList(*player);

            PlayerLeaveAfterEvent leaveEvent(player->getName(), player);
            mEventBus.after().mPlayerLeave.emit(leaveEvent);
        }
        mPluginManager->getPermissions().forgetPlayer(player->getName());
    }

    if (player != nullptr) {
        // idempotent: it also clears viewer bookkeeping of a player that never spawned
        despawnPlayerForViewers(*player);
        // the player object dies below: no actor may keep a dangling viewer pointer
        _clearVisibleActors(*player);
        getLevelFor(*player).unregisterAllChunkLoaders(player->getRuntimeId());
    }

    auto pendingForms = mModalFormCallbacks.find(id);
    if (pendingForms != mModalFormCallbacks.end()) {
        auto callbacks = std::move(pendingForms->second);
        mModalFormCallbacks.erase(pendingForms);
        if (player != nullptr) {
            for (auto &entry: callbacks)
                entry.second(*player, std::string(), ModalFormOutcome::PlayerQuit);
        }
    }
    _endDataDrivenScreens(id, DataDrivenScreenOutcome::PlayerLeft);
    if (player != nullptr && !player->getName().empty()) {
        // saved last: what a listener of the leave did to the player, its death or an emptied inventory, counts
        if (!player->isSimulated() && player->getLoginState() >= ServerPlayer::LoginState::StartGameSent)
            _queueDepartedPlayer(*player);
        EnderChestInventoryStore::getInstance().remove(player->getUniqueId());
    }
    erasePlayer(id);
    // an awake player leaving can bring the remaining sleepers up to the threshold
    if (playerWorld != nullptr)
        _updateSleepingPlayerList(*playerWorld);
    LOG_INFO(LogAreaID::Network, "%s disconnected, reason: %s", playerName.c_str(), toString(reason));
}

int64_t ServerNetworkHandler::getUptimeSeconds() const {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - mStartTime).count();
}

double ServerNetworkHandler::getTicksPerSecond() const {
    if (mTickStartSamples.size() < 2)
        return 20.0;

    const double span = std::chrono::duration<double>(mTickStartSamples.back() - mTickStartSamples.front()).count();
    if (span <= 0.0)
        return 20.0;

    const double tps = (double) (mTickStartSamples.size() - 1) / span;
    return tps > 20.0 ? 20.0 : tps;
}

double ServerNetworkHandler::getMillisecondsPerTick() const {
    if (mTickDurationSamples.empty())
        return 0.0;

    double total = 0.0;
    for (double sample: mTickDurationSamples)
        total += sample;

    return total / (double) mTickDurationSamples.size();
}

double ServerNetworkHandler::getLastTickMilliseconds() const {
    return mTickDurationSamples.empty() ? 0.0 : mTickDurationSamples.back();
}

double ServerNetworkHandler::getPeakMillisecondsPerTick() const {
    double peak = 0.0;
    for (double sample: mTickDurationSamples) {
        if (sample > peak)
            peak = sample;
    }

    return peak;
}

void ServerNetworkHandler::sendModalForm(ServerPlayer &player, uint32_t formId, const std::string &formData,
                                         ModalFormCallback callback) {
    if (!player.isSpawned() || formData.empty() || formData.size() > 1024 * 1024 || !JsonValidator(formData).parse())
        return;

    auto &callbacks = mModalFormCallbacks[player.getNetworkIdentifier()];
    if (callback)
        callbacks[formId] = std::move(callback);
    else
        callbacks.erase(formId);

    ModalFormRequestPacket request;
    request.mFormId = formId;
    request.mFormData = formData;
    mNetworkHandler->send(player.getNetworkIdentifier(), request, mCodecContext);
}

void ServerNetworkHandler::closeAllForms(ServerPlayer &player) {
    if (!player.isSpawned())
        return;

    ClientboundCloseFormPacket packet;
    mNetworkHandler->send(player.getNetworkIdentifier(), packet, mCodecContext);

    // no form id closes every data-driven screen; each comes back as ProgrammaticCloseAll
    auto playerScreens = mDataDrivenScreens.find(player.getNetworkIdentifier());
    if (playerScreens != mDataDrivenScreens.end()) {
        for (auto &entry: playerScreens->second)
            entry.second.mCloseRequested = true;
    }
    ClientboundDataDrivenUICloseScreenPacket closeScreens;
    mNetworkHandler->send(player.getNetworkIdentifier(), closeScreens, mCodecContext);
}

void ServerNetworkHandler::setMaxPlayers(int maxPlayers) {
    mMaxPlayers = maxPlayers;
    std::lock_guard<std::mutex> lock(mAnnouncementMutex);
    mAnnouncement.mMaxPlayers = maxPlayers;
}

void ServerNetworkHandler::onDataReceived(const NetworkIdentifier &id, const std::string &data) {
    if (mLeaveReasons.contains(id))
        return;
    if (!_allowPacket(id, RateLimitedPacket::Inbound))
        return;

    try {
        std::string received;
        const std::string *source = &data;
        EventSignal<DataPacketReceiveBeforeEvent> &packetReceive = mEventBus.before().mDataPacketReceive;
        if (packetReceive.hasSubscribers()) {
            received = data;
            DataPacketReceiveBeforeEvent receiveEvent(id, received);
            packetReceive.emit(receiveEvent);
            if (receiveEvent.isCancelled())
                return;
            source = &received;
        }

        ReadOnlyBinaryStream stream(*source);

        unsigned char senderSubId;
        unsigned char clientSubId;
        const MinecraftPacketIds packetId = Packet::peekId(stream, senderSubId, clientSubId);
        // PacketReceivedBeforeEvent: a cancelled packet is never parsed
        if (mScriptEngine.beforePacketReceive(id, packetId, source->size()))
            return;
        const LoginGate gate = _checkLoginState(id, packetId);
        if (gate == LoginGate::Reject) {
            _rejectBadPacket(id, "packet " + std::to_string((int) packetId) + " is not expected at this login step");
            return;
        }
        if (gate == LoginGate::Ignore)
            return;
        if (!mProperties.getAllowUnofficialClients())
            _noteJoinPacket(id, packetId);

        if (mSimulationPaused) {
            switch (packetId) {
                case MinecraftPacketIds::RequestNetworkSettings:
                case MinecraftPacketIds::Login:
                case MinecraftPacketIds::ClientToServerHandshake:
                case MinecraftPacketIds::ResourcePackClientResponse:
                case MinecraftPacketIds::ResourcePackChunkRequest:
                case MinecraftPacketIds::ClientCacheStatus:
                case MinecraftPacketIds::SetLocalPlayerAsInitialized:
                case MinecraftPacketIds::RequestChunkRadius:
                case MinecraftPacketIds::SubChunkRequest:
                case MinecraftPacketIds::NetworkStackLatency:
                case MinecraftPacketIds::ShowCredits:
                case MinecraftPacketIds::PacketViolationWarning:
                    break;
                default:
                    return;
            }
        }

        // the shared codec builds clientbound packets too; decoding those exposes unhardened client-side decoders
        if (!_isServerboundPacket(packetId)) {
            LOG_TRACE(LogAreaID::Network, "Dropping non-serverbound packet id %d from %s", (int) packetId,
                      id.getAddress().c_str());
            return;
        }

        if (!_allowGamePacket(id, packetId))
            return;

        if (packetId == MinecraftPacketIds::ScriptMessage
            || packetId == MinecraftPacketIds::ServerboundPackSettingChange) {
            const ServerPlayer *player = _getPlayer(id);
            if (player == nullptr || !player->isSpawned() || stream.getRemainingLength() > 64 * 1024)
                return;
            if (packetId == MinecraftPacketIds::ScriptMessage && !_allowPacket(id, RateLimitedPacket::ScriptMessage))
                return;
            if (packetId == MinecraftPacketIds::ServerboundPackSettingChange
                && player->getOpLevel() < CommandPermission::Host)
                return;
        }

        const PacketCodecContext &context = getCodecContext(id);
        const ProtocolCodec &codec = context.getCodec();
        std::shared_ptr<Packet> packet = codec.createPacket(packetId);
        if (!packet) {
            LOG_TRACE(LogAreaID::Network, "Unhandled packet id %d from %s", (int) packetId, id.getAddress().c_str());
            return;
        }

        packet->mSenderSubId = senderSubId;
        packet->mClientSubId = clientSubId;
        const size_t payloadStart = source->size() - stream.getRemainingLength();

        const size_t nbtTagsAllowed = (size_t) std::min(
                (double) MAX_NBT_TAGS_PER_PACKET, mRateLimiters.at(id).getAvailable(RateLimitedPacket::NbtTag));
        size_t nbtTagsLeft = nbtTagsAllowed;
        stream.limitNbtTags(&nbtTagsLeft);
        bool read = true;
        {
            ProfilerScopedSection decodeSection(mProfiler, ProfilerSection::NetworkDecode, true);
            try {
                codec.read(*packet, stream, context);
            } catch (const NbtTagLimitException &) {
                // too much for any packet ends the connection; too much for this second only drops the packet
                if (nbtTagsAllowed == MAX_NBT_TAGS_PER_PACKET)
                    throw;
                read = false;
            }
        }
        _allowPacket(id, RateLimitedPacket::NbtTag, (uint32_t) (nbtTagsAllowed - nbtTagsLeft));
        if (!read)
            return;

        if (mState->mMiddlewares.watches(packetId)) {
            _holdPacket(id, packetId, packet, source->substr(payloadStart));
            return;
        }

        ProfilerScopedSection handleSection(mProfiler, ProfilerSection::NetworkHandlePacket, true);
        packet->handle(id, *this);
    } catch (...) {
        closeAfterException(id);
    }
}

void ServerNetworkHandler::_holdPacket(const NetworkIdentifier &id, MinecraftPacketIds packetId,
                                       const std::shared_ptr<Packet> &packet, std::string payload) {
    const ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    mState->mMiddlewares.holdPacket(
            player->getRuntimeId(), player->isSpawned(), packetId, std::move(payload),
            [this, id, packetId, packet](PacketMiddlewares::Answer answer, const std::string &reason) {
                if (isLeaving(id))
                    return;
                if (answer == PacketMiddlewares::Answer::Disconnect)
                    _disconnect(id, DisconnectReason::Kicked,
                                reason.empty() ? std::string("disconnectionScreen.noReason") : reason);
                // the player may have moved to another step since
                if (answer != PacketMiddlewares::Answer::Next || _checkLoginState(id, packetId) != LoginGate::Accept)
                    return;
                try {
                    ProfilerScopedSection handleSection(mProfiler, ProfilerSection::NetworkHandlePacket, true);
                    packet->handle(id, *this);
                } catch (...) {
                    closeAfterException(id);
                }
            });
}

bool ServerNetworkHandler::canHoldPacket(MinecraftPacketIds packetId) {
    switch (packetId) {
        // the login and the terrain: holding one stalls the join, PacketMiddlewares::Step holds it whole
        case MinecraftPacketIds::RequestNetworkSettings:
        case MinecraftPacketIds::Login:
        case MinecraftPacketIds::ClientToServerHandshake:
        case MinecraftPacketIds::ClientCacheStatus:
        case MinecraftPacketIds::ResourcePackClientResponse:
        case MinecraftPacketIds::ResourcePackChunkRequest:
        case MinecraftPacketIds::SetLocalPlayerAsInitialized:
        case MinecraftPacketIds::RequestChunkRadius:
        case MinecraftPacketIds::SubChunkRequest:
        // the client predicts its movement, and the latency measures the time to answer
        case MinecraftPacketIds::PlayerAuthInput:
        case MinecraftPacketIds::NetworkStackLatency:
        case MinecraftPacketIds::PacketViolationWarning:
            return false;
        default:
            return _isServerboundPacket(packetId);
    }
}

PacketMiddlewares &ServerNetworkHandler::getMiddlewares() {
    return mState->mMiddlewares;
}

bool ServerNetworkHandler::isLeaving(const NetworkIdentifier &id) const {
    return mLeaveReasons.contains(id);
}

void ServerNetworkHandler::closeAfterException(const NetworkIdentifier &id) {
    try {
        throw;
    } catch (const BinaryDataException &exception) {
        // a decode or handler failure ends only this connection, never the server
        LOG_WARN(LogAreaID::Network, "Malformed packet from %s: %s", id.getAddress().c_str(), exception.what());
        _disconnect(id, DisconnectReason::BadPacket, "disconnectionScreen.unexpectedPacket");
    } catch (const std::exception &exception) {
        LOG_ERROR(LogAreaID::Network, "Unhandled exception while processing a packet from %s: %s",
                  id.getAddress().c_str(), exception.what());
        _disconnect(id, DisconnectReason::Unknown, "disconnectionScreen.internalError.cantConnect");
    } catch (...) {
        LOG_ERROR(LogAreaID::Network, "Unknown exception while processing a packet from %s", id.getAddress().c_str());
        _disconnect(id, DisconnectReason::Unknown, "disconnectionScreen.internalError.cantConnect");
    }
}

bool ServerNetworkHandler::_allowPacket(const NetworkIdentifier &id, RateLimitedPacket category, uint32_t cost) {
    auto limiter = mRateLimiters.find(id);
    if (limiter == mRateLimiters.end()) {
        PacketRateLimiter::Rates rates{};
        rates[(size_t) RateLimitedPacket::Inbound] = mProperties.getMaxInboundPacketsPerSecond();
        rates[(size_t) RateLimitedPacket::Command] = mProperties.getMaxCommandsPerSecond();
        rates[(size_t) RateLimitedPacket::Chat] = mProperties.getMaxChatMessagesPerSecond();
        rates[(size_t) RateLimitedPacket::FormResponse] = mProperties.getMaxFormResponsesPerSecond();
        rates[(size_t) RateLimitedPacket::Movement] = mProperties.getMaxMovementPacketsPerSecond();
        rates[(size_t) RateLimitedPacket::ViolationWarning] = 1;
        // relayed to every viewer: one a tick covers a held swing; an emote plays for seconds
        rates[(size_t) RateLimitedPacket::Sound] = 20;
        rates[(size_t) RateLimitedPacket::Animate] = 20;
        rates[(size_t) RateLimitedPacket::Emote] = 2;
        // each one rebuilds the whole view: a slider dragged across its range asks a few times
        rates[(size_t) RateLimitedPacket::ChunkRadius] = 10;
        rates[(size_t) RateLimitedPacket::PackResponse] = 10;
        rates[(size_t) RateLimitedPacket::Npc] = 20;
        rates[(size_t) RateLimitedPacket::Toggle] = 20;
        // each message can run callbacks in every script pack
        rates[(size_t) RateLimitedPacket::ScriptMessage] = 20;
        rates[(size_t) RateLimitedPacket::NbtTag] = (int) MAX_NBT_TAGS_PER_SECOND;
        // counted in sub-chunks: one full request a second
        rates[(size_t) RateLimitedPacket::SubChunk] = (int) SubChunkRequestPacket::MAX_SUB_CHUNKS;
        limiter = mRateLimiters.emplace(id, PacketRateLimiter(rates)).first;
    }

    if (limiter->second.tryAcquire(category, (double) cost))
        return true;

    // only the overall inbound budget disconnects, once; other categories drop the packet:
    // a chat or command burst does not kick
    if (category == RateLimitedPacket::Inbound && limiter->second.markFlooded()) {
        LOG_WARN(LogAreaID::Network, "Disconnecting %s for packet flooding", id.getAddress().c_str());
        _disconnect(id, DisconnectReason::BadPacket, "disconnectionScreen.unexpectedPacket");
    }

    return false;
}

bool ServerNetworkHandler::_allowGamePacket(const NetworkIdentifier &id, MinecraftPacketIds packetId) {
    const int perSecond = mProperties.getMaxGamePacketsPerSecond();
    if (perSecond <= 0)
        return true;

    switch (packetId) {
        // as many as the server's own chunks, packs, latency requests and maps in sight call for
        case MinecraftPacketIds::SubChunkRequest:
        case MinecraftPacketIds::ResourcePackChunkRequest:
        case MinecraftPacketIds::NetworkStackLatency:
        case MinecraftPacketIds::MapInfoRequest:
            return true;
        default:
            break;
    }

    GamePacketLimiter &limiter = mGamePacketLimiters.try_emplace(id, perSecond).first->second;
    limiter.count((int32_t) packetId);
    if (limiter.tryAcquire())
        return true;

    std::string sent;
    for (const auto &[kind, count]: limiter.mostSent(5))
        sent += (sent.empty() ? "" : ", ") + std::string(toString((MinecraftPacketIds) kind)) + " " + std::to_string(count);
    LOG_WARN(LogAreaID::Network, "Disconnecting %s: more packets than a player sends, in the last seconds: %s",
             id.getAddress().c_str(), sent.c_str());
    _disconnect(id, DisconnectReason::BadPacket, "disconnectionScreen.unexpectedPacket");
    return false;
}

const std::unordered_set<MinecraftPacketIds> &ServerNetworkHandler::_serverboundPackets() {
    // login/cache packets sent before a player exists, plus one entry per handle() override;
    // anything else is dropped before createPacket; _validateServerboundPackets() checks it at startup
    static const std::unordered_set<MinecraftPacketIds> allowed = {
            MinecraftPacketIds::RequestNetworkSettings,
            MinecraftPacketIds::Login,
            MinecraftPacketIds::ClientToServerHandshake,
            MinecraftPacketIds::ClientCacheStatus,
            MinecraftPacketIds::ResourcePackClientResponse,
            MinecraftPacketIds::ResourcePackChunkRequest,
            MinecraftPacketIds::SetLocalPlayerAsInitialized,
            MinecraftPacketIds::NetworkStackLatency,
            MinecraftPacketIds::PlayerAuthInput,
            MinecraftPacketIds::CompletedUsingItem,
            MinecraftPacketIds::CommandRequest,
            MinecraftPacketIds::Text,
            MinecraftPacketIds::ScriptMessage,
            MinecraftPacketIds::ServerboundPackSettingChange,
            MinecraftPacketIds::PacketViolationWarning,
            MinecraftPacketIds::RequestChunkRadius,
            MinecraftPacketIds::SubChunkRequest,
            MinecraftPacketIds::RequestAbility,
            MinecraftPacketIds::MobEquipment,
            MinecraftPacketIds::PlayerHotbar,
            MinecraftPacketIds::ItemStackRequest,
            MinecraftPacketIds::CraftingEvent,
            MinecraftPacketIds::InventoryTransaction,
            MinecraftPacketIds::ContainerClose,
            MinecraftPacketIds::VirtualContainerClose,
            MinecraftPacketIds::Interact,
            MinecraftPacketIds::PlayerAction,
            MinecraftPacketIds::Respawn,
            MinecraftPacketIds::ShowCredits,
            MinecraftPacketIds::SetPlayerGameType,
            MinecraftPacketIds::BlockActorData,
            MinecraftPacketIds::CommandBlockUpdate,
            MinecraftPacketIds::StructureBlockUpdate,
            MinecraftPacketIds::StructureTemplateDataRequest,
            MinecraftPacketIds::BlockPickRequest,
            MinecraftPacketIds::ActorPickRequest,
            MinecraftPacketIds::Emote,
            MinecraftPacketIds::ModalFormResponse,
            MinecraftPacketIds::ServerboundDataStore,
            MinecraftPacketIds::ServerboundDataDrivenScreenClosed,
            MinecraftPacketIds::UpdateClientOptions,
            MinecraftPacketIds::MapInfoRequest,
            MinecraftPacketIds::MapCreateLockedCopy,
            MinecraftPacketIds::Animate,
            MinecraftPacketIds::LevelSoundEvent,
            MinecraftPacketIds::SetDefaultGameType,
            MinecraftPacketIds::SetDifficulty,
            MinecraftPacketIds::RequestPermissions,
            MinecraftPacketIds::BookEdit,
            MinecraftPacketIds::LecternUpdate,
            MinecraftPacketIds::PositionTrackingDBClientRequest,
            MinecraftPacketIds::PlayerToggleCrafterSlotRequest,
            MinecraftPacketIds::PlayerSkin,
            MinecraftPacketIds::PlayerToggleArmorVisibilityRequest,
    };

    return allowed;
}

bool ServerNetworkHandler::_isServerboundPacket(MinecraftPacketIds packetId) {
    const std::unordered_set<MinecraftPacketIds> &allowed = _serverboundPackets();
    return allowed.find(packetId) != allowed.end();
}

void ServerNetworkHandler::_validateServerboundPackets() const {
    // a handled packet the codec cannot build would be dropped silently: log it at startup
    const ProtocolCodec &codec = mCodecContext.getCodec();
    for (const MinecraftPacketIds id: _serverboundPackets()) {
        if (!codec.supports(id))
            LOG_ERROR(LogAreaID::Network, "Serverbound packet %d is in the allowlist but not in the codec", (int) id);
    }
}

ServerNetworkHandler::LoginGate ServerNetworkHandler::_checkLoginState(const NetworkIdentifier &id,
                                                                       MinecraftPacketIds packetId) {
    using LoginState = ServerPlayer::LoginState;

    if (packetId == MinecraftPacketIds::PacketViolationWarning)
        return LoginGate::Accept;

    const ServerPlayer *player = _getPlayer(id);
    if (packetId == MinecraftPacketIds::RequestNetworkSettings)
        return player == nullptr ? LoginGate::Accept : LoginGate::Reject;

    const bool watchingCredits = player != nullptr && player->isWatchingEndCredits();
    if (packetId == MinecraftPacketIds::ShowCredits)
        return watchingCredits ? LoginGate::Accept : LoginGate::Ignore;
    if (watchingCredits && packetId != MinecraftPacketIds::NetworkStackLatency
        && packetId != MinecraftPacketIds::RequestChunkRadius && packetId != MinecraftPacketIds::SubChunkRequest)
        return LoginGate::Ignore;

    bool expected;
    switch (packetId) {
        case MinecraftPacketIds::Login:
            expected = player != nullptr && player->getLoginState() == LoginState::NetworkSettingsSent;
            break;
        case MinecraftPacketIds::ClientToServerHandshake:
            expected = player != nullptr && player->getLoginState() == LoginState::EncryptionHandshake;
            break;
        case MinecraftPacketIds::ResourcePackClientResponse:
        case MinecraftPacketIds::ResourcePackChunkRequest:
            expected = player != nullptr && player->getLoginState() == LoginState::ResourcePacksSent;
            break;
        case MinecraftPacketIds::SetLocalPlayerAsInitialized:
            if (player != nullptr && player->getLoginState() == LoginState::Spawned)
                return LoginGate::Ignore;
            // the game sends it after the spawn status: before, a modified client skips its middlewares
            if (player != nullptr && !player->mayEnterWorld()
                && mState->mMiddlewares.watches(PacketMiddlewares::Step::Spawn, player->getRuntimeId()))
                return LoginGate::Ignore;
            expected = player != nullptr && player->getLoginState() == LoginState::StartGameSent;
            break;
        default:
            return player != nullptr && player->getLoginState() >= LoginState::StartGameSent ? LoginGate::Accept
                                                                                             : LoginGate::Ignore;
    }
    return expected ? LoginGate::Accept : LoginGate::Reject;
}

const PacketCodecContext &ServerNetworkHandler::getCodecContext(const NetworkIdentifier &id) {
    const ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || player->getCodec() == nullptr)
        return mCodecContext;

    const std::shared_ptr<const ProtocolCodec> &codec = player->getCodec();
    std::unique_ptr<PacketCodecContext> &context = mProtocolContexts[codec->getProtocolVersion()];
    if (context == nullptr) {
        context = std::make_unique<PacketCodecContext>(mBlockDefinitions, mItemDefinitions, codec);
        context->setItemNetworkIds(_itemNetworkIdsFor(codec->getProtocolVersion()));
        context->setBlockNetworkIds(BlockNetworkIdTable::getNetworkIds(codec->getProtocolVersion()));
    }
    return *context;
}

std::shared_ptr<const ItemNetworkIdMap> ServerNetworkHandler::_itemNetworkIdsFor(int protocol) const {
    const std::shared_ptr<const ItemNetworkIdMap> vanilla = ItemNetworkIdTable::getNetworkIds(protocol);
    if (vanilla == nullptr)
        return nullptr;

    std::shared_ptr<ItemNetworkIdMap> map = std::make_shared<ItemNetworkIdMap>(*vanilla);
    std::vector<int32_t> colliding;
    for (const std::shared_ptr<ItemDefinition> &definition: mItemDefinitions.getAll()) {
        if (ItemNetworkIdTable::find(definition->getIdentifier()) != nullptr)
            continue;

        if (map->toCurrent(definition->getRuntimeId()) == 0)
            map->add(definition->getRuntimeId(), definition->getRuntimeId());
        else
            colliding.push_back(definition->getRuntimeId());
    }

    int32_t freeId = 1;
    for (const int32_t runtimeId: colliding) {
        while (map->toCurrent(freeId) != 0)
            ++freeId;
        map->add(runtimeId, freeId);
    }
    return map;
}

ServerPlayer *ServerNetworkHandler::_getPlayer(const NetworkIdentifier &id) {
    auto it = mPlayers.find(id);
    return it == mPlayers.end() ? nullptr : &it->second;
}

void ServerNetworkHandler::_disconnect(const NetworkIdentifier &id, DisconnectReason reason,
                                       const std::string &message) {
    ServerPlayer *player = _getPlayer(id);
    std::string text = message;
    // plain kicks only: a disconnect for a bad packet or an exploit is not up to a listener
    EventSignal<PlayerKickBeforeEvent> &kick = mEventBus.before().mPlayerKick;
    const bool kicked = reason == DisconnectReason::Kicked || reason == DisconnectReason::KickedForIdle;
    if (kicked && player != nullptr && player->isSpawned() && !player->isSimulated() && !mLeaveReasons.contains(id)
        && kick.hasSubscribers()) {
        PlayerKickBeforeEvent event(*player, text, reason == DisconnectReason::KickedForIdle);
        kick.emit(event);
        if (event.isCancelled())
            return;
        text = std::move(event.mReason);
    }
    // Keep the first reason and queue one close while waiting for the transport to report it.
    if (player != nullptr && !mLeaveReasons.try_emplace(id, text).second)
        return;
    if (player != nullptr && player->isSimulated()) {
        removeSimulatedPlayer(id);
        return;
    }
    // a player who never made it into the world: the reason is what an operator would ask about
    if (player == nullptr || !player->isSpawned())
        ServerTelemetry::getInstance().countFailure(ServerTelemetry::FailureStage::Login, (int) reason);

    DisconnectPacket disconnect;
    disconnect.mReason = (int32_t) reason;
    disconnect.mMessageSkipped = false;
    disconnect.mKickMessage = text;

    mNetworkHandler->send(id, disconnect, mCodecContext);
    mNetworkHandler->flush(id);
    // Disconnect is advisory: a hostile client can ignore it; commands are queued, the message goes out first
    mNetworkHandler->closeConnection(id);
}

void ServerNetworkHandler::_inspectSession(ServerPlayer &player) {
    // ten seconds in: the login and the first chunks of input have gone through by then
    static const int64_t SESSION_TICKS = 200;
    if (player.isSessionInspected() || player.getLoggedInTick() == 0
        || mCurrentTick - player.getLoggedInTick() < SESSION_TICKS)
        return;

    CompressedNetworkPeer::BatchTraits batches;
    if (!getNetworkHandler().getBatchTraits(player.getNetworkIdentifier(), batches) || batches.mBatches == 0)
        return;
    player.setSessionInspected();
    ClientAttestation::getInstance().inspectSession(player.getNetworkIdentifier(), batches);
}

void ServerNetworkHandler::_noteJoinPacket(const NetworkIdentifier &id, MinecraftPacketIds packetId) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;
    ServerPlayer::JoinTraits &traits = player->getJoinTraits();
    if (traits.mInspected)
        return;

    switch (packetId) {
        case MinecraftPacketIds::SetLocalPlayerAsInitialized:
            if (traits.mInitializedTick == 0) {
                traits.mInitializedTick = mCurrentTick;
                const PlayerInventory &inventory = player->getInventory();
                traits.mHandSetWhenReady = !inventory.getItemInHand().isAir() || inventory.getSelectedSlot() != 0;
            }
            break;
        case MinecraftPacketIds::MobEquipment:
            if (traits.mEquipmentTick == 0)
                traits.mEquipmentTick = mCurrentTick;
            break;
        case MinecraftPacketIds::EmoteList:
            if (traits.mEmoteListTick == 0)
                traits.mEmoteListTick = mCurrentTick;
            break;
        default:
            break;
    }
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ServerboundLoadingScreenPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || packet.mType != ServerboundLoadingScreenPacket::Type::StartLoadingScreen
        || mProperties.getAllowUnofficialClients())
        return;
    ServerPlayer::JoinTraits &traits = player->getJoinTraits();
    if (traits.mInspected)
        return;

    // the first loading screen is the join's own; every other one follows a dimension change this server sent,
    // and reports the id that change carried
    if (!traits.mSawJoinLoadingScreen) {
        traits.mSawJoinLoadingScreen = true;
    } else if (traits.mPendingLoadingScreens > 0) {
        traits.mPendingLoadingScreens--;
        if ((!packet.mHasLoadingScreenId || packet.mLoadingScreenId != traits.mLoadingScreenId)
            && traits.mLoadingScreensWithoutId < 255)
            traits.mLoadingScreensWithoutId++;
    } else if (traits.mUnmatchedLoadingScreens < 255) {
        traits.mUnmatchedLoadingScreens++;
    }
}

void ServerNetworkHandler::_inspectJoin(ServerPlayer &player) {
    // ten seconds after the client said it was ready: a client that joins for someone else only relays that
    // player's own packets once the player has loaded
    static const int64_t JOIN_TICKS = 200;
    ServerPlayer::JoinTraits &traits = player.getJoinTraits();
    if (traits.mInspected || traits.mInitializedTick == 0 || mCurrentTick - traits.mInitializedTick < JOIN_TICKS)
        return;
    traits.mInspected = true;

    // ticks from SetLocalPlayerAsInitialized, 0 when the packet came first, 255 when it did not come
    auto after = [&traits](int64_t tick) -> uint8_t {
        if (tick == 0)
            return 255;
        return (uint8_t) std::max<int64_t>(0, std::min<int64_t>(254, tick - traits.mInitializedTick));
    };
    ClientAttestation::JoinObservation observation;
    observation.mUnmatchedLoadingScreens = traits.mUnmatchedLoadingScreens;
    observation.mLoadingScreensWithoutId = traits.mLoadingScreensWithoutId;
    observation.mHandSetWhenReady = traits.mHandSetWhenReady;
    observation.mEquipmentAfter = after(traits.mEquipmentTick);
    observation.mSkinHasEmotes = traits.mSkinHasEmotes;
    observation.mEmoteListAfter = after(traits.mEmoteListTick);
    ClientAttestation::getInstance().inspectJoin(player.getNetworkIdentifier(), observation);
}

void ServerNetworkHandler::_rejectBadPacket(const NetworkIdentifier &id, const std::string &reason) {
    LOG_WARN(LogAreaID::Network, "Bad packet from %s: %s", id.getAddress().c_str(), reason.c_str());
    _disconnect(id, DisconnectReason::BadPacket, "disconnectionScreen.unexpectedPacket");
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const RequestNetworkSettingsPacket &packet) {
    LoginHandler::handleRequestNetworkSettings(*this, id, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const LoginPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr) {
        _disconnect(id, DisconnectReason::UnexpectedPacket, "disconnectionScreen.unexpectedPacket");
        return;
    }

    // the server listens before the first auth keys arrive: checked now, a signed login would read as unsigned
    if (AuthKeyProvider::getInstance().isFetchingFirstKeys()) {
        for (LoginAwaitingKeys &waiting: mLoginsAwaitingKeys) {
            if (waiting.mId == id) {
                waiting.mPacket = packet;
                return;
            }
        }
        mLoginsAwaitingKeys.push_back(LoginAwaitingKeys{id, packet, std::chrono::steady_clock::now()});
        return;
    }

    LoginHandler::handleLogin(*this, id, *player, packet);
}

void ServerNetworkHandler::_retryLoginsAwaitingKeys() {
    if (mLoginsAwaitingKeys.empty())
        return;

    // a fetch with no network can take its full HTTP timeouts: past the wait, checked without the keys
    const bool fetching = AuthKeyProvider::getInstance().isFetchingFirstKeys();
    const std::chrono::steady_clock::time_point expired = std::chrono::steady_clock::now() - LOGIN_KEY_WAIT;
    std::vector<LoginAwaitingKeys> ready;
    for (auto it = mLoginsAwaitingKeys.begin(); it != mLoginsAwaitingKeys.end();) {
        if (fetching && it->mReceived > expired) {
            ++it;
            continue;
        }
        ready.push_back(std::move(*it));
        it = mLoginsAwaitingKeys.erase(it);
    }

    for (const LoginAwaitingKeys &login: ready) {
        // disconnected while waiting: nobody to log in
        ServerPlayer *player = _getPlayer(login.mId);
        if (player != nullptr)
            LoginHandler::handleLogin(*this, login.mId, *player, login.mPacket);
    }
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ClientToServerHandshakePacket &packet) {
    (void) packet;

    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr) {
        _disconnect(id, DisconnectReason::UnexpectedPacket, "disconnectionScreen.unexpectedPacket");
        return;
    }

    LoginHandler::handleClientToServerHandshake(*this, id, *player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const DisconnectPacket &packet) {
    // the client announces its own departure: close now instead of waiting for the transport timeout
    onConnectionClosed(id, DisconnectFailReason::Disconnected, packet.mKickMessage);
    mNetworkHandler->closeConnection(id);
}

void ServerNetworkHandler::onEncryptionEnabled(const NetworkIdentifier &id, bool usesAccountKey) {
    if (ServerPlayer *player = _getPlayer(id))
        LoginHandler::encryptionEnabled(*player, usesAccountKey);
}

void ServerNetworkHandler::onConnectionFailed(const NetworkIdentifier &id) {
    LOG_WARN(LogAreaID::Network, "Closing %s after a packet transport failure", id.getAddress().c_str());
    _disconnect(id, DisconnectReason::BadPacket, "disconnectionScreen.unexpectedPacket");
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ResourcePackClientResponsePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !_allowPacket(id, RateLimitedPacket::PackResponse))
        return;

    LoginHandler::handleResourcePackClientResponse(*this, id, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ResourcePackChunkRequestPacket &packet) {
    LoginHandler::handleResourcePackChunkRequest(*this, id, packet);
}

void ServerNetworkHandler::_sendStartGame(ServerPlayer &player) {
    LoginHandler::sendStartGame(*this, player);
}

void ServerNetworkHandler::_sendEntityData(ServerPlayer &player, OwnFlags ownFlags) {
    SetActorDataPacket entityData;
    entityData.mRuntimeActorId = (int64_t) player.getRuntimeId();
    // the client puts this state back at that input and replays what it did since: at 0 it overwrites the current one,
    // and undoes the swim or the sprint begun while it was on its way
    entityData.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
    entityData.mMetadata = _buildPlayerData(player);
    entityData.mProperties = player.getNetworkProperties();

    const NetworkIdentifier &own = player.getNetworkIdentifier();
    const bool omitOwnFlags = ownFlags == OwnFlags::WhenChanged && player.getClientFlags() == player.getFlags();
    std::vector<NetworkIdentifier> recipients;
    for (const auto &entry: mPlayers) {
        if (entry.first != own && entry.second.isSpawned())
            recipients.push_back(entry.first);
    }
    mNetworkHandler->sendToMany(recipients, entityData, mCodecContext);

    // a size sent again could undo the pose the client took since
    const std::pair<float, float> size{player.getBodyWidth(), player.getBodyHeight()};
    const bool omitOwnSize = player.getClientBodySize() == size;
    player.setClientBodySize(size.first, size.second);
    if (!omitOwnFlags)
        player.setClientFlags(player.getFlags());
    std::erase_if(entityData.mMetadata.mEntries, [&](const EntityDataEntry &entry) {
        if (entry.mId == ActorFlags::WIDTH_DATA_ID || entry.mId == ActorFlags::HEIGHT_DATA_ID)
            return omitOwnSize;
        return omitOwnFlags && (entry.mId == ActorFlags::FLAGS_DATA_ID || entry.mId == ActorFlags::FLAGS_2_DATA_ID
                                || entry.mId == ActorFlags::FLAGS_3_DATA_ID);
    });
    mNetworkHandler->send(own, entityData, mCodecContext);
}

// the game sends a player's property change to that player too: its own renderer reads them
void ServerNetworkHandler::syncPlayerProperties(ServerPlayer &player) {
    SetActorDataPacket entityData;
    entityData.mRuntimeActorId = (int64_t) player.getRuntimeId();
    entityData.mProperties = player.getNetworkProperties();
    entityData.mTick = (int64_t) mCurrentTick;
    sendToPlayerViewers(player, entityData, true);
}

void ServerNetworkHandler::updatePlayerNameTag(ServerPlayer &player, std::string nameTag) {
    player.setPluginNameTag(std::move(nameTag));
    if (isTransportReady() && player.isSpawned())
        _sendEntityData(player, OwnFlags::WhenChanged);
}

EntityDataMap ServerNetworkHandler::_buildPlayerData(ServerPlayer &player) {
    EntityDataMap metadata;

    // the client takes the size of every player, its own included, from here: without the height of the pose it
    // swims and crawls with a standing box
    std::vector<std::pair<int32_t, float>> dimensions{{ActorFlags::WIDTH_DATA_ID, player.getBodyWidth()},
                                                      {ActorFlags::HEIGHT_DATA_ID, player.getBodyHeight()}};
    if (player.hasScaleOverride())
        dimensions.insert(dimensions.begin(), {ActorFlags::SCALE_DATA_ID, player.getScale()});
    for (const auto &[id, value]: dimensions) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Float;
        entry.mFloatValue = value;
        metadata.mEntries.push_back(entry);
    }

    const std::pair<int32_t, EntityDefinitions::ComponentId> variants[] = {
        {ActorFlags::VARIANT_DATA_ID, EntityDefinitions::ComponentId::Variant},
        {ActorFlags::MARK_VARIANT_DATA_ID, EntityDefinitions::ComponentId::MarkVariant},
    };
    for (const auto &[id, component]: variants) {
        const auto *variant = player.getDefinition().getFields<EntityDefinitions::VariantValue>(component);
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Int;
        // sent without one too: the group that had it can be gone
        entry.mIntValue = variant == nullptr ? 0 : variant->mDataValue;
        metadata.mEntries.push_back(entry);
    }

    if (const auto &nameTag = player.getPluginNameTag()) {
        EntityDataEntry name;
        name.mId = 4;
        name.mFormat = EntityDataFormat::String;
        name.mStringValue = *nameTag;
        metadata.mEntries.push_back(std::move(name));
    }

    if (!player.getScoreTag().empty()) {
        EntityDataEntry score;
        score.mId = ActorFlags::SCORE_TAG_DATA_ID;
        score.mFormat = EntityDataFormat::String;
        score.mStringValue = player.getScoreTag();
        metadata.mEntries.push_back(std::move(score));
    }

    EntityDataEntry alwaysShowNameTag;
    alwaysShowNameTag.mId = ActorFlags::ALWAYS_SHOW_NAME_TAG_DATA_ID;
    alwaysShowNameTag.mFormat = EntityDataFormat::Byte;
    alwaysShowNameTag.mByteValue = 1;
    metadata.mEntries.push_back(alwaysShowNameTag);

    EntityDataEntry flags;
    flags.mId = ActorFlags::FLAGS_DATA_ID;
    flags.mFormat = EntityDataFormat::Long;
    flags.mLongValue = player.getFlags().getLowBits();
    metadata.mEntries.push_back(flags);

    EntityDataEntry flags2;
    flags2.mId = ActorFlags::FLAGS_2_DATA_ID;
    flags2.mFormat = EntityDataFormat::Long;
    flags2.mLongValue = player.getFlags().getHighBits();
    metadata.mEntries.push_back(flags2);

    EntityDataEntry flags3;

    flags3.mId = ActorFlags::FLAGS_3_DATA_ID;

    flags3.mFormat = EntityDataFormat::Long;

    flags3.mLongValue = player.getFlags().getExtendedBits();
    metadata.mEntries.push_back(flags3);

    EntityDataEntry nameplateDistance;

    nameplateDistance.mId = ActorFlags::NAMEPLATE_RENDER_DISTANCE_DATA_ID;

    nameplateDistance.mFormat = EntityDataFormat::Float;

    nameplateDistance.mFloatValue = player.getNameplateRenderDistance();

    metadata.mEntries.push_back(nameplateDistance);

    EntityDataEntry playerFlags;
    playerFlags.mId = ActorFlags::PLAYER_FLAGS_DATA_ID;
    playerFlags.mFormat = EntityDataFormat::Byte;
    playerFlags.mByteValue = player.isSleeping() ? ActorFlags::PLAYER_FLAG_SLEEP : 0;
    metadata.mEntries.push_back(playerFlags);

    EntityDataEntry air;
    air.mId = ActorFlags::AIR_SUPPLY_DATA_ID;
    air.mFormat = EntityDataFormat::Short;
    air.mShortValue = (int16_t) player.getAirSupply();
    metadata.mEntries.push_back(air);

    EntityDataEntry maxAir;
    maxAir.mId = ActorFlags::AIR_SUPPLY_MAX_DATA_ID;
    maxAir.mFormat = EntityDataFormat::Short;
    maxAir.mShortValue = (int16_t) ServerPlayer::MAX_AIR_SUPPLY;
    metadata.mEntries.push_back(maxAir);

    EntityDataEntry visibleEffects;
    visibleEffects.mId = ActorFlags::VISIBLE_MOB_EFFECTS_DATA_ID;
    visibleEffects.mFormat = EntityDataFormat::Long;
    visibleEffects.mLongValue = player.getVisibleEffectsData();
    metadata.mEntries.push_back(visibleEffects);

    EntityDataEntry bedEnterPosition;
    bedEnterPosition.mId = ActorFlags::BED_ENTER_POSITION_DATA_ID;
    bedEnterPosition.mFormat = EntityDataFormat::Vector3f;
    bedEnterPosition.mVector3fValue = player.getBedEnterPosition();
    metadata.mEntries.push_back(bedEnterPosition);

    if (player.isSleeping()) {
        EntityDataEntry bedPosition;
        bedPosition.mId = ActorFlags::BED_POSITION_DATA_ID;
        bedPosition.mFormat = EntityDataFormat::Vector3i;
        bedPosition.mVector3iValue = player.getSleepingPosition();
        metadata.mEntries.push_back(bedPosition);
    }

    return metadata;
}

bool ServerNetworkHandler::isAllowListed(ServerPlayer &player) {
    if (!mProperties.getAllowList())
        return true;

    return mAllowList.isAllowed(player.getName(), player.getXuid());
}

void ServerNetworkHandler::setAllowListEnabled(bool enabled) {
    mProperties.setProperty("allow-list", enabled ? "true" : "false");

    if (enabled)
        kickNotAllowListedPlayers();
}

void ServerNetworkHandler::kickNotAllowListedPlayers() {
    for (auto &entry: mPlayers) {
        if (entry.second.getLoginState() < ServerPlayer::LoginState::LoggedIn)
            continue;

        if (!isAllowListed(entry.second))
            _disconnect(entry.first, DisconnectReason::NotAllowed, NOT_ALLOW_LISTED_MESSAGE);
    }
}

void ServerNetworkHandler::setPlayerOpLevel(ServerPlayer &player, CommandPermission level) {
    const bool ignoredProtection = PlayerAccess::ignoresSpawnProtection(*this, player);
    player.setOpLevel(level);
    if (PlayerAccess::ignoresSpawnProtection(*this, player) != ignoredProtection)
        SpawnDenyBlocks::showAll(*this, player, ignoredProtection);
    mChannels.refresh();
    _sendAbilities(player);

    mCommandLists.refresh(player);

    if (level != CommandPermission::Any)
        player.sendTranslation("commands.op.success", {player.getName()});
    else
        player.sendTranslation("commands.deop.success", {player.getName()});
}

void ServerNetworkHandler::recordPlayerOpLevel(ServerPlayer &player, CommandPermission level) {
    // with online-mode on, a player without an account got in as an exception: their name is not proven
    if (level == CommandPermission::Any)
        mOps.removeOp(player.getName(), player.getXuid());
    else if (!player.getXuid().empty() || !mProperties.getOnlineMode())
        mOps.addOp(player.getName(), player.getXuid(), level);

    setPlayerOpLevel(player, level);
}

CommandPermission ServerNetworkHandler::resolveOpLevel(const ServerPlayer &player) {
    if (mProperties.getOnlineMode()) {
        mOps.bindXuid(player.getName(), player.getXuid());
        return mOps.getLevel(player.getXuid());
    }

    const CommandPermission level = mOps.getLevel(player.getXuid());
    return level == CommandPermission::Any ? mOps.getNameLevel(player.getName()) : level;
}

void ServerNetworkHandler::queueConsoleCommand(const std::string &commandLine) {
    std::lock_guard<std::mutex> lock(mConsoleQueueMutex);
    mConsoleQueue.push(commandLine);
}

void ServerNetworkHandler::executeConsoleCommand(std::string commandLine) {
    EventSignal<ServerCommandBeforeEvent> &serverCommand = mEventBus.before().mServerCommand;
    if (serverCommand.hasSubscribers()) {
        ServerCommandBeforeEvent event(commandLine);
        serverCommand.emit(event);
        if (event.isCancelled())
            return;
    }
    ServerCommandOrigin sender(this);
    mCommands.dispatch(sender, commandLine);
}

void ServerNetworkHandler::postToMainThread(std::function<void()> task) {
    if (task == nullptr)
        return;

    std::lock_guard<std::mutex> lock(mMainThreadTaskMutex);
    mMainThreadTasks.push_back(std::move(task));
}

void ServerNetworkHandler::_sendAbilities(ServerPlayer &player) {
    LoginHandler::sendAbilities(*this, player);
}

void ServerNetworkHandler::_sendBiomeDefinitions(ServerPlayer &player) {
    LoginHandler::sendBiomeDefinitions(*this, player);
}

void ServerNetworkHandler::_sendItemComponents(ServerPlayer &player) {
    LoginHandler::sendItemComponents(*this, player);
}

void ServerNetworkHandler::_sendActorIdentifiers(ServerPlayer &player) {
    LoginHandler::sendActorIdentifiers(*this, player);
}

void ServerNetworkHandler::_buildCraftingData() {
    LoginHandler::buildCraftingData(*this);
}

void ServerNetworkHandler::_sendCraftingData(ServerPlayer &player) {
    LoginHandler::sendCraftingData(*this, player);
}

void ServerNetworkHandler::_buildCreativeContent() {
    LoginHandler::buildCreativeContent(*this);
}

void ServerNetworkHandler::_sendCreativeContent(ServerPlayer &player) {
    LoginHandler::sendCreativeContent(*this, player);
}

void ServerNetworkHandler::_sendInventory(ServerPlayer &player) {
    InventoryHandler::sendInventory(*this, player);
}

void ServerNetworkHandler::_sendAvailableCommands(ServerPlayer &player) {
    LoginHandler::sendAvailableCommands(*this, player);
}

void ServerNetworkHandler::_sendAttributes(ServerPlayer &player, bool movementChange) {
    LoginHandler::sendAttributes(*this, player, movementChange);
}

void ServerNetworkHandler::_broadcastEntityEvent(const Actor &entity, uint8_t eventId) {
    _broadcastEntityEvent(entity, eventId, 0);
}

void ServerNetworkHandler::_broadcastEntityEvent(const Actor &entity, uint8_t eventId, int32_t eventData) {
    ActorEventPacket event;
    event.mRuntimeActorId = entity.getRuntimeId();
    event.mEventId = eventId;
    event.mEventData = eventData;
    event.mHasFirePosition = false;

    sendToActorViewers(entity, event, true);
}

namespace {
}
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ModalFormResponsePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || packet.mHasFormData == packet.mHasCancelReason)
        return;

    if (!_allowPacket(id, RateLimitedPacket::FormResponse))
        return;

    const bool cancelled = packet.mHasCancelReason;
    if (cancelled && (int) packet.mCancelReason < (int) ModalFormResponsePacket::CancelReason::UserClosed)
        return;
    if (cancelled && (int) packet.mCancelReason > (int) ModalFormResponsePacket::CancelReason::UserBusy)
        return;
    if (!cancelled
        && (packet.mFormData.empty() || packet.mFormData.size() > 1024 * 1024
            || !JsonValidator(packet.mFormData).parse()))
        return;

    auto playerCallbacks = mModalFormCallbacks.find(id);
    if (playerCallbacks == mModalFormCallbacks.end())
        return;

    auto callbackIt = playerCallbacks->second.find(packet.mFormId);
    if (callbackIt == playerCallbacks->second.end())
        return;

    ModalFormCallback callback = std::move(callbackIt->second);
    playerCallbacks->second.erase(callbackIt);
    if (playerCallbacks->second.empty())
        mModalFormCallbacks.erase(playerCallbacks);

    if (callback)
        callback(*player, cancelled ? std::string() : packet.mFormData,
                 !cancelled ? ModalFormOutcome::Answered
                 : packet.mCancelReason == ModalFormResponsePacket::CancelReason::UserBusy
                         ? ModalFormOutcome::UserBusy
                         : ModalFormOutcome::UserClosed);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerSkinPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || player->isDead() || !isValidSkin(packet.mSkin)
        || !isSkinWithinLimits(packet.mSkin))
        return;

    const Uuid playerUuid = Uuid::fromString(player->getUuid());
    const Uuid emptyUuid;
    if (playerUuid != emptyUuid && packet.mUuid != emptyUuid && packet.mUuid != playerUuid)
        return;

    if (player->changedSkinWithin(mProperties.getSkinChangeCooldown())) {
        LOG_WARN(LogAreaID::Server, "Player %s changed skin too quickly", player->getName().c_str());
        return;
    }

    SerializedSkin skin = packet.mSkin;
    normalizeSkin(skin);

    const SerializedSkin &currentSkin = player->getSkin();
    if (currentSkin.mFullSkinId == skin.mFullSkinId && currentSkin.mSkinData.mWidth == skin.mSkinData.mWidth
        && currentSkin.mSkinData.mHeight == skin.mSkinData.mHeight
        && currentSkin.mSkinData.mData == skin.mSkinData.mData)
        return;

    EventSignal<PlayerSkinChangeBeforeEvent> &skinChange = mEventBus.before().mPlayerSkinChange;
    if (skinChange.hasSubscribers()) {
        PlayerSkinChangeBeforeEvent event(*player, currentSkin, skin);
        skinChange.emit(event);
        if (event.isCancelled())
            return;
    }
    player->setSkin(skin);
    player->markSkinChanged();

    PlayerSkinPacket update = packet;
    update.mUuid = LoginHandler::playerListUuid(*player);
    update.mSkin = player->getSkin();
    update.mNewSkinName = skin.mSkinId;
    update.mOldSkinName.clear();
    // a skin is heavy: one encoding for everyone, unless a hook decides recipient by recipient
    const bool individualHooks = mNetworkHandler->hasSendHook();
    std::vector<NetworkIdentifier> recipients;
    for (auto &entry: mPlayers) {
        if (!entry.second.isSpawned())
            continue;
        if (individualHooks)
            mNetworkHandler->send(entry.first, update, mCodecContext);
        else
            recipients.push_back(entry.first);
    }
    if (!individualHooks)
        mNetworkHandler->sendToMany(recipients, update, mCodecContext);
}

ItemActor *ServerNetworkHandler::dropItem(Level &level, Vector3f position, const ItemStack &item,
                                          Vector3f motion, int pickupDelay, Actor *dropper) {
    if (mDropCapture != nullptr) {
        if (!item.isAir() && item.mCount > 0)
            mDropCapture->mItems.push_back(item);
        return nullptr;
    }
    ItemActor *dropped = ItemActorHandler::dropItem(*this, level, position, item, motion, pickupDelay);
    if (dropper == nullptr || dropped == nullptr || !mScriptEngine.hasSubscribers("after.entityItemDrop"))
        return dropped;

    const uint64_t runtimeId = dropped->getRuntimeId();
    mScriptEngine.onEntityItemDrop(*dropper, *dropped);
    return getItemEntityByRuntimeId(runtimeId);
}

void ServerNetworkHandler::_sendChunks(ServerPlayer &player) {
    ChunkStreamHandler::tick(*this, player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const SetLocalPlayerAsInitializedPacket &packet) {
    (void) packet;

    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    LoginHandler::handleSetLocalPlayerAsInitialized(*this, *player);

    PlayerJoinAfterEvent joinEvent(*player);
    mEventBus.after().mPlayerJoin.emit(joinEvent);

    PlayerSpawnAfterEvent spawnEvent(*player, true);
    mEventBus.after().mPlayerSpawn.emit(spawnEvent);
}

void ServerNetworkHandler::_addToPlayerList(ServerPlayer &player) {
    LoginHandler::addToPlayerList(*this, player);
}

void ServerNetworkHandler::_removeFromPlayerList(ServerPlayer &player) {
    LoginHandler::removeFromPlayerList(*this, player);
}

bool ServerNetworkHandler::acceptsPlayerMessage(const ServerPlayer &player, std::string &message) {
    if (!_allowPacket(player.getNetworkIdentifier(), RateLimitedPacket::Chat))
        return false;

    message = message.substr(0, message.find('\n'));
    if (message.find_first_not_of(" \t\r") == std::string::npos)
        return false;

    const int maxLength = mProperties.getMaxChatMessageLength();
    return maxLength <= 0 || message.size() <= (size_t) maxLength;
}

bool ServerNetworkHandler::isCommandDisabledFor(const ServerPlayer &player, const Command &command) const {
    if (player.getCommandPermission() > CommandPermission::Any)
        return false;

    const std::vector<std::string> &aliases = command.getAliases();
    for (const std::string &name: mProperties.getDisabledCommands()) {
        if (name == command.getName() || std::find(aliases.begin(), aliases.end(), name) != aliases.end())
            return true;
    }
    return false;
}

void ServerNetworkHandler::broadcastSystemMessage(const std::string &message) {
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            entry.second.sendMessage(message);
    }
}

void ServerNetworkHandler::broadcastTranslation(const std::string &key, const std::vector<std::string> &parameters) {
    TextPacket text;
    text.mType = TextPacket::Type::Translation;
    text.mMessage = key;
    text.mParameters = parameters;
    text.mNeedsTranslation = true;

    // one encoding for the crowd, not one a player
    std::vector<NetworkIdentifier> recipients;
    recipients.reserve(mPlayers.size());
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            recipients.push_back(entry.first);
    }
    mNetworkHandler->sendToMany(recipients, text, mCodecContext);
}

void ServerNetworkHandler::broadcastTranslated(const Translatable &translatable) {
    std::vector<ServerPlayer *> players;
    players.reserve(mPlayers.size());
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            players.push_back(&entry.second);
    }
    sendTranslated(players, translatable);
}

void ServerNetworkHandler::sendTranslated(const std::vector<ServerPlayer *> &players,
                                          const Translatable &translatable) {
    const Localization &localization = Localization::getInstance();
    std::unordered_map<Localization::LocaleId, std::vector<NetworkIdentifier>> byLocale;
    for (const ServerPlayer *player: players)
        byLocale[localization.resolveLocale(player->getLocale())].push_back(player->getNetworkIdentifier());

    for (const auto &[locale, recipients]: byLocale) {
        TextPacket text;
        if (translatable.mClientSide) {
            text.mType = TextPacket::Type::Translation;
            text.mMessage = translatable.mKey;
            text.mParameters = localization.clientParameters(translatable, locale);
            text.mNeedsTranslation = true;
        } else {
            text.mType = TextPacket::Type::Raw;
            text.mMessage = localization.resolveTranslatable(translatable, locale);
        }
        mNetworkHandler->sendToMany(recipients, text, mCodecContext);
    }
}

void ServerNetworkHandler::broadcastWorldTime(World &world) {
    SetTimePacket packet;
    packet.mTime = (int32_t) world.getOverworld().getDayTime();
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && entry.second.getWorldId() == world.getId())
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
}

bool ServerNetworkHandler::changeGameRule(World &world, const std::string &name, const std::string &value) {
    if (!_applyGameRule(world, name, value))
        return false;

    const GameRules::Rule *rule = world.getOverworld().getGameRules().find(name);
    mScriptEngine.onGameRuleChange(rule->mName, rule->mType == GameRuleData::Type::Bool, rule->mBoolValue,
                                   rule->mIntValue);
    return true;
}

void ServerNetworkHandler::changeScriptGameRule(const std::string &name, const std::string &value) {
    World &defaultWorld = mWorlds.getDefault();
    for (World *world: mWorlds.getWorlds()) {
        if (world != &defaultWorld)
            _applyGameRule(*world, name, value);
    }
    // last: its change event fires once, with every world up to date
    if (changeGameRule(defaultWorld, name, value))
        mScriptGameRules.insert(name);
}

bool ServerNetworkHandler::_applyGameRule(World &world, const std::string &name, const std::string &value) {
    Level &overworld = world.getOverworld();
    GameRules &rules = overworld.getGameRules();
    EventSignal<GameRuleChangeBeforeEvent> &gameRuleChange = mEventBus.before().mGameRuleChange;
    if (gameRuleChange.hasSubscribers() && rules.find(name) != nullptr) {
        GameRuleChangeBeforeEvent event(overworld, world.getName(), name, value);
        gameRuleChange.emit(event);
        if (event.isCancelled())
            return false;
    }
    if (!rules.setFromString(name, value))
        return false;

    const GameRules::Rule *rule = rules.find(name);
    GameRulesChangedPacket changed;
    changed.mGameRules.push_back(rules.toChangedNetwork(*rule));
    for (auto &entry: mPlayers) {
        if (entry.second.getWorldId() == world.getId())
            mNetworkHandler->send(entry.first, changed, mCodecContext);
    }

    overworld.saveGameRules();
    if (rule->mName == "invisiblearmor") {
        for (auto &entry: mPlayers) {
            if (entry.second.isSpawned() && entry.second.getWorldId() == world.getId())
                InventoryHandler::sendArmorContent(*this, entry.second);
        }
    }
    return true;
}

void ServerNetworkHandler::_sendWorldState(ServerPlayer &player) {
    World &world = getWorldFor(player);
    const GameRules &rules = world.getOverworld().getGameRules();

    SetTimePacket time;
    time.mTime = (int32_t) world.getOverworld().getDayTime();
    sendPacketTo(player.getNetworkIdentifier(), time);

    GameRulesChangedPacket changed;
    for (const GameRules::Rule &rule: rules.getRules())
        changed.mGameRules.push_back(rules.toChangedNetwork(rule));
    sendPacketTo(player.getNetworkIdentifier(), changed);

    sendWeatherTo(player);
}

void ServerNetworkHandler::setDefaultGameType(GameType gameType) {
    static const char *const NAMES[] = {"survival", "creative", "adventure"};
    const int index = (int) gameType;
    mProperties.setProperty("gamemode", index >= 0 && index < 3 ? NAMES[index] : "spectator");
    _updateDiscoveryProperties();
}

void ServerNetworkHandler::setDifficulty(const std::string &difficulty) {
    mProperties.setProperty("difficulty", difficulty);
}

void ServerNetworkHandler::setCommandsEnabled(bool enabled) {
    mProperties.setProperty("allow-cheats", enabled ? "true" : "false");

    SetCommandsEnabledPacket packet;
    packet.mCommandsEnabled = enabled;
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
}

void ServerNetworkHandler::changeDifficulty(Difficulty difficulty) {
    static const char *const NAMES[] = {"peaceful", "easy", "normal", "hard"};
    const Difficulty previous = mProperties.getDifficulty();
    EventSignal<DifficultyChangeAfterEvent> &difficultyChange = mEventBus.after().mDifficultyChange;
    setDifficulty(NAMES[(size_t) difficulty]);

    SetDifficultyPacket packet;
    packet.mDifficulty = (uint32_t) difficulty;
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
    if (previous != difficulty && difficultyChange.hasSubscribers()) {
        DifficultyChangeAfterEvent event(getLevel(), previous, difficulty);
        difficultyChange.emit(event);
    }
}

void ServerNetworkHandler::changeWorldSpawn(Level &level, const Vector3i &spawn) {
    const Vector3i previous = level.getSpawnPosition();
    const auto showDenied = [&](bool denied) {
        for (auto &entry: mPlayers) {
            if (!PlayerAccess::ignoresSpawnProtection(*this, entry.second) && entry.second.isIn(level))
                SpawnDenyBlocks::showAll(*this, entry.second, denied);
        }
    };
    showDenied(false);
    level.setSpawnPosition(spawn);
    showDenied(true);
    level.saveLevelDat();
    EventSignal<WorldSpawnChangeAfterEvent> &spawnChange = mEventBus.after().mWorldSpawnChange;
    if (spawnChange.hasSubscribers()) {
        WorldSpawnChangeAfterEvent event(level, previous);
        spawnChange.emit(event);
    }

    SetSpawnPositionPacket packet;
    packet.mSpawnType = SetSpawnPositionPacket::Type::WorldSpawn;
    packet.mBlockPosition = spawn;
    packet.mDimensionId = level.getDimensionId();
    packet.mSpawnPosition = spawn;
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned())
            mNetworkHandler->send(entry.first, packet, mCodecContext);
    }
}

void ServerNetworkHandler::sendPacketTo(const NetworkIdentifier &id, const Packet &packet) {
    mNetworkHandler->send(id, packet, mCodecContext);
}

void ServerNetworkHandler::onReceiveIPSupport(RakPeerHelper::IPSupport support) {
    if (mNetherNetInstance == nullptr)
        return;

    const ConnectionDefinition &definition = mNetherNetInstance->getConnectionDefinition();

    if (support == RakPeerHelper::IPSupport::IPv4 || support == RakPeerHelper::IPSupport::Both)
        LOG_INFO(LogAreaID::Network, "IPv4 supported, port: %u: Used for gameplay", definition.mPort);

    if (support == RakPeerHelper::IPSupport::IPv6 || support == RakPeerHelper::IPSupport::Both)
        LOG_INFO(LogAreaID::Network, "IPv6 supported, port: %u: Used for gameplay", definition.mPortV6);
}

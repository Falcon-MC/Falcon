#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/BlockActionHandler.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "Core/Math/MathConstants.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/ChunkEncodeAhead.h"
#include "Network/Handler/SpawnDenyBlocks.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Event/EventBus.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/NetworkChunkPublisherUpdatePacket.h"
#include "World/Level/LevelGen/Structure/StructureFeature.h"
#include "World/Level/TickingAreaManager.h"
#include "World/Level/World.h"
#include "Server/PropertiesSettings.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

int32_t ChunkStreamHandler::streamRadius(const ChunkStreamState &state, const Level &level) {
    const int32_t limit = level.getViewDistance();
    return state.mRadius > 0 ? std::min(state.mRadius, limit) : limit;
}

namespace {
    const double MIN_FOV_CHECK_DISTANCE = 4.0;
    const uint64_t DESTINATION_PRIORITY_TICKS = 200;
    // bound a scan of resident or client-built chunks after a view changes
    const size_t MAX_SCANNED_PER_TICK = 1024;
    // queued chunks a prediction of the next sends looks at: the nearest decide a tick's sends
    const size_t SEND_QUEUE_PEEK = 128;
    // pending chunk bytes shared by every player, and the most one player holds: alone, a player flying fast needs
    // more than one tick of chunks waiting on the network thread
    const size_t TOTAL_QUEUED_CHUNK_BYTES = 16 * 1024 * 1024;
    const size_t MAX_QUEUED_CHUNK_BYTES_PER_PLAYER = 1024 * 1024;

    // the most one player is sent: at flying speed a view of 32 takes in more than 20 new chunks a tick
    const unsigned MAX_SENDS_PER_TICK_PER_PLAYER = 48;

    unsigned sendsPerTickFor(ServerNetworkHandler &owner) {
        const unsigned players = (unsigned) std::max<size_t>(1, owner.getPlayers().size());
        return std::clamp(ChunkStreamHandler::TOTAL_SENDS_PER_TICK / players, ChunkStreamHandler::MAX_SENDS_PER_TICK,
                          MAX_SENDS_PER_TICK_PER_PLAYER);
    }

    size_t queuedChunkBytesFor(ServerNetworkHandler &owner) {
        const size_t players = std::max<size_t>(1, owner.getPlayers().size());
        return std::clamp(TOTAL_QUEUED_CHUNK_BYTES / players, ChunkStreamHandler::MAX_QUEUED_CHUNK_BYTES,
                          MAX_QUEUED_CHUNK_BYTES_PER_PLAYER);
    }
    const double MIN_FOV_CHECK_DISTANCE_SQUARED = MIN_FOV_CHECK_DISTANCE * MIN_FOV_CHECK_DISTANCE;

    bool isInFieldOfView(const ChunkStreamState &state, int32_t dx, int32_t dz, double squaredDistance) {
        if (squaredDistance < MIN_FOV_CHECK_DISTANCE_SQUARED)
            return true;

        const double projection = state.mComparatorDirX * dx + state.mComparatorDirZ * dz;
        static const double cosFov = std::cos((double) ChunkStreamHandler::FIELD_OF_VIEW_DEGREES
                                              * MathConstants::DEGREES_TO_RADIANS);
        return projection >= 0.0 && projection * projection >= squaredDistance * cosFov * cosFov;
    }

    // chunks in front first, then nearest; the few closest always count as visible:
    // the ground underfoot never waits on looking away
    bool comesBefore(const ChunkStreamState &state, int64_t left, int64_t right) {
        const int32_t leftDx = ChunkStreamHandler::unpackChunkX(left) - state.mComparatorChunkX;
        const int32_t leftDz = ChunkStreamHandler::unpackChunkZ(left) - state.mComparatorChunkZ;
        const int32_t rightDx = ChunkStreamHandler::unpackChunkX(right) - state.mComparatorChunkX;
        const int32_t rightDz = ChunkStreamHandler::unpackChunkZ(right) - state.mComparatorChunkZ;

        const double leftDistance = (double) leftDx * leftDx + (double) leftDz * leftDz;
        const double rightDistance = (double) rightDx * rightDx + (double) rightDz * rightDz;

        const bool leftInFov = isInFieldOfView(state, leftDx, leftDz, leftDistance);
        const bool rightInFov = isInFieldOfView(state, rightDx, rightDz, rightDistance);

        if (leftInFov != rightInFov)
            return leftInFov;

        return leftDistance < rightDistance;
    }

    // binary heap over a vector, comparator reversed: the best chunk at the front
    void makeQueue(const ChunkStreamState &state, std::vector<int64_t> &queue) {
        std::make_heap(queue.begin(), queue.end(),
                       [&state](int64_t left, int64_t right) { return comesBefore(state, right, left); });
    }

    void aimComparator(ChunkStreamState &state, int32_t chunkX, int32_t chunkZ, float yaw) {
        state.mComparatorChunkX = chunkX;
        state.mComparatorChunkZ = chunkZ;
        state.mComparatorYaw = yaw;
        const double yawRadians = (double) yaw * MathConstants::DEGREES_TO_RADIANS;
        state.mComparatorDirX = -std::sin(yawRadians);
        state.mComparatorDirZ = std::cos(yawRadians);
    }

    void refreshComparatorContext(ChunkStreamState &state, const ServerPlayer &player) {
        const Vector3f position = player.getPosition();
        const int32_t x = (int32_t) std::floor(position.x) >> 4;
        const int32_t z = (int32_t) std::floor(position.z) >> 4;
        const float yaw = player.getRotation().y;
        const bool moved = x != state.mComparatorChunkX || z != state.mComparatorChunkZ;
        const bool turned = yaw != state.mComparatorYaw
                            && std::abs(std::remainder(yaw - state.mComparatorYaw, 360.0f)) >= 15.0f;
        if (!moved && !turned && (state.mComparatorDirX != 0.0 || state.mComparatorDirZ != 0.0))
            return;

        aimComparator(state, x, z, yaw);

        // both heaps must keep the comparator they were built with
        makeQueue(state, state.mSendQueue);
        makeQueue(state, state.mReadyToSend);
    }

    void pushQueue(const ChunkStreamState &state, std::vector<int64_t> &queue, int64_t hash) {
        queue.push_back(hash);
        std::push_heap(queue.begin(), queue.end(),
                       [&state](int64_t left, int64_t right) { return comesBefore(state, right, left); });
    }

    int64_t popQueue(const ChunkStreamState &state, std::vector<int64_t> &queue) {
        std::pop_heap(queue.begin(), queue.end(),
                      [&state](int64_t left, int64_t right) { return comesBefore(state, right, left); });

        const int64_t hash = queue.back();
        queue.pop_back();
        return hash;
    }

    // Client side generation from server.properties; every player of a level follows it. The client only knows the
    // game's own terrain.
    bool isClientSideGeneration(const ServerNetworkHandler &owner, const Level &level) {
        return owner.getProperties().getClientSideChunkGenerationEnabled() && level.getGeneratorName().empty();
    }

    // A chunk the server holds with all eight neighbours decorated, without loading anything. It is what the
    // publisher view takes as it is even when the player view leaves it to
    // the client, because another player or a ticking area made the server build it.
    bool isBuiltWithNeighbours(const Level &level, int32_t chunkX, int32_t chunkZ) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            for (int32_t dz = -1; dz <= 1; ++dz) {
                if (!level.isChunkPopulated(chunkX + dx, chunkZ + dz))
                    return false;
            }
        }
        return true;
    }

    /**
     * Inputs of ClientSideGeneration::isServerBuilt for one player and tick, built on first use: most ticks
     * decide no chunk at all.
     */
    class BuildDecision {
    public:
        BuildDecision(ServerNetworkHandler &owner, ServerPlayer &player, Level &level, int32_t chunkRadius)
                : mOwner(owner), mPlayer(player), mLevel(level), mChunkRadius(chunkRadius) {}

        bool isServerBuilt(int32_t chunkX, int32_t chunkZ) {
            if (!mReady)
                _prepare();
            return ClientSideGeneration::isServerBuilt(chunkX, chunkZ, mContext);
        }

    private:
        void _prepare() {
            mReady = true;
            const PropertiesSettings &properties = mOwner.getProperties();
            const int32_t tickRange = properties.getTickDistance();
            const int32_t viewRadius = ClientSideGeneration::computeViewRadius(mChunkRadius, tickRange);
            mContext.mBuildRadius = ClientSideGeneration::computeServerBuildRadius(mPlayer.getServerBuildRatio(),
                                                                                   viewRadius, tickRange);

            for (auto &entry: mOwner.getPlayers()) {
                const ServerPlayer &other = entry.second;
                if (other.getLoginState() < ServerPlayer::LoginState::StartGameSent || !other.isIn(mLevel))
                    continue;

                const Vector3f position = other.getPosition();
                mContext.mPlayerChunks.emplace_back((int32_t) std::floor(position.x) >> 4,
                                                    (int32_t) std::floor(position.z) >> 4);
            }
            mContext.mPlayerCount = std::max<size_t>(mContext.mPlayerChunks.size(), 1);

            for (const TickingArea &area: mOwner.getWorldOf(mLevel).getTickingAreas().getAreas()) {
                if (area.mDimension != mLevel.getDimensionType())
                    continue;

                ClientSideGeneration::TickingAreaBounds bounds;
                bounds.mMinChunkX = area.mMinX >> 4;
                bounds.mMinChunkZ = area.mMinZ >> 4;
                bounds.mMaxChunkX = area.mMaxX >> 4;
                bounds.mMaxChunkZ = area.mMaxZ >> 4;
                mContext.mTickingAreas.push_back(bounds);
            }

            Level *level = &mLevel;
            mContext.mIsSaved = [level](int32_t chunkX, int32_t chunkZ) { return level->isChunkSaved(chunkX, chunkZ); };

            if (mLevel.getDimensionType() != DimensionType::Overworld)
                return;

            std::shared_ptr<std::vector<const StructureFeature *>> features =
                    std::make_shared<std::vector<const StructureFeature *>>();
            const std::string names = properties.getClientSideChunkGenerationServerStructures();
            size_t start = 0;
            while (start <= names.size()) {
                size_t end = names.find(',', start);
                if (end == std::string::npos)
                    end = names.size();

                std::string name = names.substr(start, end - start);
                name.erase(0, name.find_first_not_of(' '));
                name.erase(name.find_last_not_of(' ') + 1);
                if (const StructureFeature *feature = StructureFeature::get(name))
                    features->push_back(feature);
                start = end + 1;
            }
            if (features->empty())
                return;

            mContext.mIsForced = [level, features](int32_t chunkX, int32_t chunkZ) {
                return level->isNearStructure(*features, chunkX, chunkZ);
            };
        }

        ServerNetworkHandler &mOwner;
        ServerPlayer &mPlayer;
        Level &mLevel;
        int32_t mChunkRadius;
        bool mReady = false;
        ClientSideGeneration::BuildContext mContext;
    };

    void updateInRadiusChunks(ChunkStreamState &state, int32_t viewDistance, int32_t centerX, int32_t centerZ) {
        state.mInRadius.clear();

        for (int32_t dx = -viewDistance; dx <= viewDistance; ++dx) {
            for (int32_t dz = -viewDistance; dz <= viewDistance; ++dz) {
                if (dx * dx + dz * dz > viewDistance * viewDistance)
                    continue;

                state.mInRadius.insert(ChunkStreamHandler::packChunk(centerX + dx, centerZ + dz));
            }
        }
    }

    void removeOutOfRadiusChunks(ChunkStreamState &state, ServerNetworkHandler &owner, ServerPlayer &player) {
        const auto &sent = player.getSentChunks();
        Level &level = owner.getLevelFor(player);

        for (auto it = sent.begin(); it != sent.end();) {
            if (state.mInRadius.find(*it) != state.mInRadius.end()) {
                ++it;
                continue;
            }

            level.unregisterChunkLoader(player.getRuntimeId(), ChunkStreamHandler::unpackChunkX(*it),
                                        ChunkStreamHandler::unpackChunkZ(*it));
            it = player.forgetSentChunk(it);
            BlockActionHandler::invalidateViewerBatch();
        }
    }

    void updateChunkSendingQueue(ChunkStreamState &state, ServerPlayer &player, Level &level) {
        const std::unordered_set<int64_t> &sent = player.getSentChunks();

        // an overlapping view can keep its pending requests and packets
        std::erase_if(state.mWaitingForLoad, [&state, &level](int64_t hash) {
            if (state.mInRadius.contains(hash))
                return false;

            level.cancelChunkRequest(ChunkStreamHandler::unpackChunkX(hash),
                                     ChunkStreamHandler::unpackChunkZ(hash));
            return true;
        });
        std::unordered_set<int64_t> pending(state.mReadyToSend.begin(), state.mReadyToSend.end());
        pending.insert(state.mWaitingForLoad.begin(), state.mWaitingForLoad.end());
        state.mSendQueue.clear();
        state.mLoadTick = UINT64_MAX;
        for (const int64_t hash: state.mInRadius) {
            if (!sent.contains(hash) && !pending.contains(hash))
                state.mSendQueue.push_back(hash);
        }

        makeQueue(state, state.mSendQueue);
    }

    void pruneQueueOutOfRadius(ChunkStreamState &state, std::vector<int64_t> &queue, Level &level, uint64_t loaderId) {
        std::vector<int64_t> kept;
        kept.reserve(queue.size());

        for (const int64_t hash: queue) {
            if (state.mInRadius.find(hash) != state.mInRadius.end())
                kept.push_back(hash);
            else if (level.unregisterChunkLoader(loaderId, ChunkStreamHandler::unpackChunkX(hash),
                                                 ChunkStreamHandler::unpackChunkZ(hash)))
                level.cancelChunkRequest(ChunkStreamHandler::unpackChunkX(hash),
                                         ChunkStreamHandler::unpackChunkZ(hash));
        }

        queue.swap(kept);
        makeQueue(state, queue);
    }

    unsigned loadQueuedChunks(ChunkStreamState &state, ServerNetworkHandler &owner, ServerPlayer &player,
                              unsigned limit) {
        if (state.mSendQueue.empty() && state.mWaitingForLoad.empty())
            return 0;
        state.mLoadTick = owner.getChunkStreamTick();

        Level &level = owner.getLevelFor(player);
        const bool clientSideGeneration = isClientSideGeneration(owner, level);
        const uint32_t worldId = level.getWorldId();
        const bool foreignTerrain = state.mTerrainOriginWorld.value_or(worldId) != worldId;
        BuildDecision decision(owner, player, level, ChunkStreamHandler::streamRadius(state, level));
        const auto letClientBuild = [&](int32_t x, int32_t z, int64_t hash) {
            if (!clientSideGeneration || foreignTerrain || state.mTerrainRefresh.contains(hash)
                || decision.isServerBuilt(x, z))
                return false;

            if (isBuiltWithNeighbours(level, x, z))
                pushQueue(state, state.mReadyToSend, hash);
            else
                state.mClientBuilt.push_back(hash);
            return true;
        };

        // a finished chunk can be sent even if a nearer chunk is still missing and all workers are busy
        size_t waiting = 0;
        for (const int64_t hash: state.mWaitingForLoad) {
            const int32_t x = ChunkStreamHandler::unpackChunkX(hash);
            const int32_t z = ChunkStreamHandler::unpackChunkZ(hash);
            if (letClientBuild(x, z, hash))
                continue;
            if (level.isChunkPopulated(x, z)) {
                pushQueue(state, state.mReadyToSend, hash);
            } else if (level.isChunkRequested(x, z)) {
                state.mWaitingForLoad[waiting++] = hash;
            } else {
                pushQueue(state, state.mSendQueue, hash);
            }
        }
        state.mWaitingForLoad.resize(waiting);

        unsigned requested = 0;
        std::vector<int64_t> retry;
        for (size_t scanned = 0; !state.mSendQueue.empty() && scanned < MAX_SCANNED_PER_TICK; ++scanned) {
            const int64_t hash = state.mSendQueue.front();
            const int32_t x = ChunkStreamHandler::unpackChunkX(hash);
            const int32_t z = ChunkStreamHandler::unpackChunkZ(hash);

            if (letClientBuild(x, z, hash)) {
                popQueue(state, state.mSendQueue);
                continue;
            }
            if (level.isChunkPopulated(x, z)) {
                popQueue(state, state.mSendQueue);
                pushQueue(state, state.mReadyToSend, hash);
                continue;
            }
            if (level.isChunkRequested(x, z)) {
                popQueue(state, state.mSendQueue);
                state.mWaitingForLoad.push_back(hash);
                continue;
            }
            if (requested == limit || !level.canRequestChunk())
                break;

            popQueue(state, state.mSendQueue);
            level.requestChunkAsync(x, z);
            if (level.isChunkRequested(x, z)) {
                state.mWaitingForLoad.push_back(hash);
                ++requested;
            } else {
                retry.push_back(hash);
            }
        }
        for (const int64_t hash: retry)
            pushQueue(state, state.mSendQueue, hash);
        return requested;
    }

    unsigned sendBudgetFor(ServerNetworkHandler &owner, bool spawning, bool loadingDestination) {
        if (spawning)
            return (unsigned) ChunkStreamHandler::SPAWN_CHUNK_COUNT;
        if (owner.isJoinBurst() && !loadingDestination)
            return ChunkStreamHandler::JOIN_BURST_SENDS_PER_TICK;
        return ChunkStreamHandler::getSendsPerTick(owner);
    }

    // players sent the same chunk revision share one encoding and one compression
    void sendChunk(ServerNetworkHandler &owner, ServerPlayer &player, Level &level, int32_t chunkX, int32_t chunkZ,
                   int64_t hash) {
        const NetworkIdentifier &id = player.getNetworkIdentifier();
        const PacketCodecContext &context = owner.getCodecContext(id);
        const ChunkPacketCache::Stamp stamp = ChunkStreamHandler::chunkStamp(owner, level, chunkX, chunkZ);

        const ChunkPacketCache::Key key{&level, hash, &context};
        owner.getNetworkHandler().sendShared(
                id, owner.getChunkPacketCache().get(key, stamp, owner.getChunkStreamTick(), [&]() {
                    if (stamp.mAnchor)
                        return ChunkStreamHandler::writeChunkAnchorPacket(level.getChunk(chunkX, chunkZ),
                                                                           level.getDimensionId(), context);

                    const uint32_t subChunks = (uint32_t) level.getChunkSubChunkCount(chunkX, chunkZ);
                    return ChunkStreamHandler::writeChunkPacket(
                            chunkX, chunkZ, level.getDimensionId(), subChunks,
                            level.getChunkData(chunkX, chunkZ, context.getBlockNetworkIds()) + stamp.mBlockActors,
                            context);
                }));
    }

    void sendReadyChunks(ChunkStreamState &state, ServerNetworkHandler &owner, ServerPlayer &player) {
        if (state.mSendTick != owner.getChunkStreamTick()) {
            state.mSendTick = owner.getChunkStreamTick();
            state.mSendsThisTick = 0;
        }
        // the spawn status waits on the nearest chunks: one tick sends them, their compression is shared;
        // meanwhile players already in hold back the link and the clients' decoding
        const bool spawning = !player.hasSpawnChunksReady();
        const bool loadingDestination = state.mDestinationPriorityUntil > owner.getChunkStreamTick();
        const unsigned budget = sendBudgetFor(owner, spawning, loadingDestination);
        if (state.mReadyToSend.empty() || state.mSendsThisTick >= budget)
            return;

        // chunks encoded faster than the network thread compresses only pile up and delay everything else
        NetworkHandler &network = owner.getNetworkHandler();
        const NetworkIdentifier &id = player.getNetworkIdentifier();
        const size_t queuedBytes = queuedChunkBytesFor(owner);
        const auto hasRoom = [&]() {
            return spawning || network.getPendingOutboundBytes(id) < queuedBytes;
        };
        if (!hasRoom())
            return;

        Level &level = owner.getLevelFor(player);
        const bool clientSideGeneration = isClientSideGeneration(owner, level);

        // The client discards chunks outside the last publisher radius it received, so the
        // publisher update has to go out before the chunks themselves. Under client side generation the
        // update follows its own schedule, and the view only moves when it is sent.
        if (!clientSideGeneration) {
            const Vector3f position = player.getPosition();
            NetworkChunkPublisherUpdatePacket publisher;
            publisher.mPosition = Vector3i((int32_t) position.x, (int32_t) position.y, (int32_t) position.z);
            publisher.mRadius = (uint32_t) (ChunkStreamHandler::streamRadius(state, level) * 16);
            owner.getNetworkHandler().send(id, publisher, owner.getCodecContext());
        }

        const auto &sent = player.getSentChunks();
        unsigned added = 0;

        // Encoding a chunk and loading its block entities runs on the main thread, so a burst
        // of ready chunks after a teleport is spread over several ticks in priority order.
        while (!state.mReadyToSend.empty() && state.mSendsThisTick < budget && hasRoom()) {
            const int64_t hash = popQueue(state, state.mReadyToSend);

            if (state.mInRadius.find(hash) == state.mInRadius.end()) {
                if (player.forgetSentChunk(hash))
                    BlockActionHandler::invalidateViewerBatch();
                level.unregisterChunkLoader(player.getRuntimeId(), ChunkStreamHandler::unpackChunkX(hash),
                                            ChunkStreamHandler::unpackChunkZ(hash));
                continue;
            }

            if (sent.find(hash) != sent.end())
                continue;

            const int32_t chunkX = ChunkStreamHandler::unpackChunkX(hash);
            const int32_t chunkZ = ChunkStreamHandler::unpackChunkZ(hash);
            if (!level.isChunkPopulated(chunkX, chunkZ)) {
                // a delayed send can outlive an orphaned chunk
                pushQueue(state, state.mSendQueue, hash);
                continue;
            }

            sendChunk(owner, player, level, chunkX, chunkZ, hash);
            level.registerChunkLoader(player.getRuntimeId(), chunkX, chunkZ);
            player.rememberSentChunk(hash);
            // with section requests the terrain comes later, and the deny blocks with it
            if (!owner.getProperties().getSubChunkRequestsEnabled())
                SpawnDenyBlocks::show(owner, player, chunkX, chunkZ);
            state.mTerrainRefresh.erase(hash);
            BlockActionHandler::invalidateViewerBatch();
            if (sent.size() >= ChunkStreamHandler::SPAWN_CHUNK_COUNT)
                state.mDestinationPriorityUntil = 0;
            EventSignal<PlayerChunkSentAfterEvent> &chunkSent = owner.getEventBus().after().mPlayerChunkSent;
            if (chunkSent.hasSubscribers()) {
                PlayerChunkSentAfterEvent event(player, level, chunkX, chunkZ);
                chunkSent.emit(event);
            }
            ++added;
            ++state.mSendsThisTick;

            // every chunk sent under client side generation is one the server built, and the
            // client learns it from the next publisher update.
            if (clientSideGeneration) {
                state.mSavedChunks.add(chunkX, chunkZ);
                state.mChunkSentSinceUpdate = true;
                state.mLastChunkSent = std::chrono::steady_clock::now();
            }
        }

        player.addSentChunkCount(added);
    }
}

ChunkPacketCache::Stamp ChunkStreamHandler::chunkStamp(ServerNetworkHandler &owner, Level &level, int32_t chunkX,
                                                       int32_t chunkZ) {
    ChunkPacketCache::Stamp stamp;
    const LevelChunk &levelChunk = level.getChunk(chunkX, chunkZ);
    stamp.mInstance = levelChunk.getNetworkInstance();
    stamp.mRevision = levelChunk.getNetworkRevision();

    // anchors carry biomes only, the section request reads the current block actors
    stamp.mAnchor = owner.getProperties().getSubChunkRequestsEnabled();
    if (stamp.mAnchor)
        return stamp;

    BlockActorStore &blockActors = level.getBlockActors();
    if (blockActors.isChunkLoaded(chunkX, chunkZ)) {
        stamp.mBlockActors = blockActors.encodeChunkNetwork(chunkX, chunkZ);
        return stamp;
    }
    // read from storage once a tick: the copy made ahead of this send already did
    const ChunkEncodeAhead *ahead = owner.getChunkEncodeAhead();
    const std::string *stored =
            ahead == nullptr ? nullptr
                             : ahead->findStoredBlockActors(level, packChunk(chunkX, chunkZ), stamp.mInstance,
                                                            stamp.mRevision);
    stamp.mBlockActors =
            stored != nullptr ? *stored : BlockActorStore::encodeNetwork(level.loadBlockEntities(chunkX, chunkZ));
    return stamp;
}

std::string ChunkStreamHandler::writeChunkAnchorPacket(const LevelChunk &chunk, int32_t dimension,
                                                       const PacketCodecContext &context) {
    LevelChunkPacket packet;
    packet.mChunkX = chunk.getX();
    packet.mChunkZ = chunk.getZ();
    packet.mDimension = dimension;
    packet.mCachingEnabled = false;
    packet.mSubChunksLength = 0;
    packet.mRequestSubChunks = true;
    packet.mSubChunkLimit = chunk.getNetworkSubChunkCount();
    packet.mData = chunk.encodeNetworkAnchor();

    BinaryStream stream;
    packet.writeWithHeader(stream, context);
    return stream.getBuffer();
}

std::string ChunkStreamHandler::writeChunkPacket(int32_t chunkX, int32_t chunkZ, int32_t dimension, uint32_t subChunks,
                                                 std::string data, const PacketCodecContext &context) {
    LevelChunkPacket chunk;
    chunk.mChunkX = chunkX;
    chunk.mChunkZ = chunkZ;
    chunk.mDimension = dimension;
    chunk.mCachingEnabled = false;
    chunk.mSubChunksLength = subChunks;
    chunk.mRequestSubChunks = false;
    chunk.mData = std::move(data);

    BinaryStream stream;
    chunk.writeWithHeader(stream, context);
    return stream.getBuffer();
}

std::vector<int64_t> ChunkStreamHandler::spawnChunks(int32_t chunkX, int32_t chunkZ, float yaw, int32_t radius) {
    ChunkStreamState state;
    aimComparator(state, chunkX, chunkZ, yaw);
    updateInRadiusChunks(state, radius, chunkX, chunkZ);
    std::vector<int64_t> chunks(state.mInRadius.begin(), state.mInRadius.end());
    std::sort(chunks.begin(), chunks.end(),
              [&state](int64_t left, int64_t right) { return comesBefore(state, left, right); });
    chunks.resize(std::min(chunks.size(), SPAWN_CHUNK_COUNT));
    return chunks;
}

void ChunkStreamHandler::peekNextSends(ServerNetworkHandler &owner, ServerPlayer &player, std::vector<int64_t> &out) {
    const ChunkStreamState &state = player.getChunkStreamState();
    if (state.mReadyToSend.empty() && state.mSendQueue.empty())
        return;

    // the limits sendReadyChunks applies at the start of its tick
    const bool spawning = !player.hasSpawnChunksReady();
    const bool loadingDestination = state.mDestinationPriorityUntil > owner.getChunkStreamTick();
    const unsigned budget = sendBudgetFor(owner, spawning, loadingDestination);
    unsigned picked = state.mSendTick == owner.getChunkStreamTick() ? state.mSendsThisTick : 0;
    if (picked >= budget)
        return;
    if (!spawning
        && owner.getNetworkHandler().getPendingOutboundBytes(player.getNetworkIdentifier())
                   >= queuedChunkBytesFor(owner))
        return;

    std::vector<int64_t> queue = state.mReadyToSend;
    // most chunks reach the ready queue in loadQueuedChunks just before their send: the ones it would move now
    // join, from the front of the load queue
    Level &level = owner.getLevelFor(player);
    if (!isClientSideGeneration(owner, level) && state.mLoadTick != owner.getChunkStreamTick()) {
        std::vector<int64_t> loading = state.mSendQueue;
        for (size_t looked = 0; looked < SEND_QUEUE_PEEK && !loading.empty(); ++looked) {
            const int64_t hash = popQueue(state, loading);
            const int32_t chunkX = unpackChunkX(hash);
            const int32_t chunkZ = unpackChunkZ(hash);
            if (level.isChunkPopulated(chunkX, chunkZ))
                queue.push_back(hash);
        }
        makeQueue(state, queue);
    }

    const std::unordered_set<int64_t> &sent = player.getSentChunks();
    while (picked < budget && !queue.empty()) {
        const int64_t hash = popQueue(state, queue);
        if (state.mInRadius.find(hash) == state.mInRadius.end() || sent.find(hash) != sent.end())
            continue;
        out.push_back(hash);
        ++picked;
    }
}

namespace {
    Vector3i publisherPosition(const ServerPlayer &player) {
        const Vector3f position = player.getPosition();
        return Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                        (int32_t) std::floor(position.z));
    }

    // the update carries the chunks sent since the previous one, then the view follows it.
    void publishClientSideGeneration(ChunkStreamState &state, ServerNetworkHandler &owner, ServerPlayer &player) {
        Level &level = owner.getLevelFor(player);
        const int32_t radius = ChunkStreamHandler::streamRadius(state, level);
        const Vector3i position = publisherPosition(player);
        const uint32_t blockRadius = (uint32_t) (radius * 16);
        if (!ChunkStreamHandler::isPublisherUpdateDue(state, position, blockRadius, std::chrono::steady_clock::now()))
            return;

        NetworkChunkPublisherUpdatePacket publisher;
        publisher.mPosition = position;
        publisher.mRadius = blockRadius;
        publisher.mSavedChunks = state.mSavedChunks.drain();
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), publisher, owner.getCodecContext());

        const bool radiusChanged = !state.mPublished || state.mPublisherRadius != blockRadius;
        state.mPublished = true;
        state.mForcePublisherMove = false;
        state.mChunkSentSinceUpdate = false;
        state.mPublisherPosition = position;
        state.mPublisherRadius = blockRadius;

        const int64_t centre = ChunkStreamHandler::packChunk(position.x >> 4, position.z >> 4);
        if (centre == state.mLastLoaderChunk && !radiusChanged)
            return;

        state.mLastLoaderChunk = centre;
        updateInRadiusChunks(state, radius, position.x >> 4, position.z >> 4);
        std::erase_if(state.mTerrainRefresh, [&state](int64_t hash) { return !state.mInRadius.contains(hash); });
        removeOutOfRadiusChunks(state, owner, player);
        pruneQueueOutOfRadius(state, state.mReadyToSend, level, player.getRuntimeId());
        // The chunks left to the client go back through the decision with the rest of the queue.
        state.mClientBuilt.clear();
        state.mClientBuiltCursor = 0;
        updateChunkSendingQueue(state, player, owner.getLevelFor(player));
    }

    // Chunks left to the client are sent once the server holds them for another reason, like the publisher
    // view picking up chunks another view loaded. A few are looked at each tick.
    void recheckClientBuilt(ChunkStreamState &state, ServerNetworkHandler &owner, ServerPlayer &player) {
        static const size_t CHECKS_PER_TICK = 64;
        if (state.mClientBuilt.empty())
            return;

        const Level &level = owner.getLevelFor(player);
        const std::unordered_set<int64_t> &sent = player.getSentChunks();
        for (size_t checked = 0; checked < CHECKS_PER_TICK && !state.mClientBuilt.empty(); ++checked) {
            if (state.mClientBuiltCursor >= state.mClientBuilt.size())
                state.mClientBuiltCursor = 0;

            const int64_t hash = state.mClientBuilt[state.mClientBuiltCursor];
            const bool inRadius = state.mInRadius.find(hash) != state.mInRadius.end();
            const bool built = inRadius && sent.find(hash) == sent.end()
                               && isBuiltWithNeighbours(level, ChunkStreamHandler::unpackChunkX(hash),
                                                        ChunkStreamHandler::unpackChunkZ(hash));
            if (inRadius && !built) {
                ++state.mClientBuiltCursor;
                continue;
            }

            state.mClientBuilt[state.mClientBuiltCursor] = state.mClientBuilt.back();
            state.mClientBuilt.pop_back();
            if (built)
                pushQueue(state, state.mReadyToSend, hash);
        }
    }
}

bool ChunkStreamHandler::isPublisherUpdateDue(const ChunkStreamState &state, const Vector3i &position, uint32_t radius,
                                              std::chrono::steady_clock::time_point now) {
    if (state.mChunkSentSinceUpdate) {
        const int64_t elapsed =
                std::chrono::duration_cast<std::chrono::nanoseconds>(now - state.mLastChunkSent).count();
        if (elapsed < ClientSideGeneration::PUBLISHER_DELAY_NANOSECONDS)
            return false;
    }

    if (!state.mPublished || state.mPublisherRadius != radius || !state.mSavedChunks.empty())
        return true;

    const int64_t threshold = state.mForcePublisherMove ? 0 : ClientSideGeneration::PUBLISHER_MOVE_THRESHOLD;
    const int64_t dx = (int64_t) position.x - state.mPublisherPosition.x;
    const int64_t dy = (int64_t) position.y - state.mPublisherPosition.y;
    const int64_t dz = (int64_t) position.z - state.mPublisherPosition.z;
    return dx * dx + dy * dy + dz * dz >= threshold * threshold;
}

void ChunkStreamHandler::dropPendingChunks(ChunkStreamState &state) {
    state.mSendQueue.clear();
    state.mWaitingForLoad.clear();
    state.mLoadTick = UINT64_MAX;
    state.mDestinationPriorityUntil = 0;
    state.mReadyToSend.clear();
    state.mClientBuilt.clear();
    state.mClientBuiltCursor = 0;
}

bool ChunkStreamHandler::isInActorRange(const Vector3f &viewer, const Vector3f &position) {
    return isInActorChunkRange((int32_t) std::floor(viewer.x) >> 4, (int32_t) std::floor(viewer.z) >> 4,
                               (int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4);
}

int64_t ChunkStreamHandler::packChunk(int32_t chunkX, int32_t chunkZ) {
    return ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
}

bool ChunkStreamHandler::isPositionRelevant(ServerPlayer &player, const Level &level, const Vector3i &position) {
    const ChunkStreamState &state = player.getChunkStreamState();
    if (state.mLastLoaderChunk == INT64_MAX || !player.isIn(level))
        return false;
    // the view centre is the corner of its chunk, its radius in blocks
    const int64_t dx = (int64_t) position.x - 16 * (int64_t) unpackChunkX(state.mLastLoaderChunk);
    const int64_t dz = (int64_t) position.z - 16 * (int64_t) unpackChunkZ(state.mLastLoaderChunk);
    const int64_t reach = 16 * (int64_t) streamRadius(state, level) + 46;
    return dx * dx + dz * dz < reach * reach;
}

int32_t ChunkStreamHandler::unpackChunkX(int64_t hash) {
    return (int32_t) (hash >> 32);
}

int32_t ChunkStreamHandler::unpackChunkZ(int64_t hash) {
    return (int32_t) (hash & 0xffffffff);
}

void ChunkStreamHandler::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    ChunkStreamState &state = player.getChunkStreamState();

    refreshComparatorContext(state, player);

    const bool clientSideGeneration = isClientSideGeneration(owner, owner.getLevelFor(player));
    if (clientSideGeneration) {
        // ServerPlayer::tick moves the publisher before sending its queue.
        publishClientSideGeneration(state, owner, player);
    } else {
        const int64_t loaderChunk = packChunk(state.mComparatorChunkX, state.mComparatorChunkZ);
        if (loaderChunk != state.mLastLoaderChunk) {
            state.mLastLoaderChunk = loaderChunk;
            updateInRadiusChunks(state, streamRadius(state, owner.getLevelFor(player)), state.mComparatorChunkX,
                                 state.mComparatorChunkZ);
            removeOutOfRadiusChunks(state, owner, player);
            pruneQueueOutOfRadius(state, state.mReadyToSend, owner.getLevelFor(player), player.getRuntimeId());
            updateChunkSendingQueue(state, player, owner.getLevelFor(player));
        }
    }

    if (state.mLoadTick != owner.getChunkStreamTick())
        loadQueuedChunks(state, owner, player, 0);
    sendReadyChunks(state, owner, player);
    if (clientSideGeneration)
        recheckClientBuilt(state, owner, player);

    player.setLastChunkPosition(state.mComparatorChunkX, state.mComparatorChunkZ);
}

unsigned ChunkStreamHandler::getSendsPerTick(ServerNetworkHandler &owner) {
    return sendsPerTickFor(owner);
}

unsigned ChunkStreamHandler::admitQueuedChunks(ServerNetworkHandler &owner, ServerPlayer &player, unsigned limit) {
    return loadQueuedChunks(player.getChunkStreamState(), owner, player, limit);
}

void ChunkStreamHandler::handleTeleport(ServerNetworkHandler &owner, ServerPlayer &player) {
    ChunkStreamState &state = player.getChunkStreamState();

    refreshComparatorContext(state, player);
    // cleared by a dimension change: without it no tick streams a chunk
    player.setLastChunkPosition(state.mComparatorChunkX, state.mComparatorChunkZ);

    // The view moves with the next publisher update, which a teleport no longer makes wait for distance.
    if (isClientSideGeneration(owner, owner.getLevelFor(player))) {
        // the old view would keep sending and rearm the publisher delay; its chunks are never registered as loaded
        dropPendingChunks(state);
        state.mDestinationPriorityUntil = owner.getChunkStreamTick() + DESTINATION_PRIORITY_TICKS;
        state.mForcePublisherMove = true;
        publishClientSideGeneration(state, owner, player);
        loadQueuedChunks(state, owner, player, 0);
        sendReadyChunks(state, owner, player);
        return;
    }
    state.mLastLoaderChunk = packChunk(state.mComparatorChunkX, state.mComparatorChunkZ);

    // the full view around the destination: a short hop keeps what the client holds, tick() only redoes
    // this when the chunk changes
    updateInRadiusChunks(state, streamRadius(state, owner.getLevelFor(player)), state.mComparatorChunkX,
                         state.mComparatorChunkZ);
    removeOutOfRadiusChunks(state, owner, player);

    pruneQueueOutOfRadius(state, state.mReadyToSend, owner.getLevelFor(player), player.getRuntimeId());
    updateChunkSendingQueue(state, player, owner.getLevelFor(player));

    state.mDestinationPriorityUntil =
            player.getSentChunks().size() < SPAWN_CHUNK_COUNT
                    ? owner.getChunkStreamTick() + DESTINATION_PRIORITY_TICKS
                    : 0;
    loadQueuedChunks(state, owner, player, 0);
    sendReadyChunks(state, owner, player);
}

void ChunkStreamHandler::invalidateChunk(ServerPlayer &player, int64_t hash) {
    ChunkStreamState &state = player.getChunkStreamState();

    // a sent chunk outside the radius stays in the sent set: leaving the radius still releases its loader
    if (state.mInRadius.find(hash) == state.mInRadius.end())
        return;

    if (!player.forgetSentChunk(hash))
        return;
    BlockActionHandler::invalidateViewerBatch();

    pushQueue(state, state.mReadyToSend, hash);
}

void ChunkStreamHandler::handleViewDistanceChange(ServerNetworkHandler &owner, ServerPlayer &player) {
    ChunkStreamState &state = player.getChunkStreamState();

    refreshComparatorContext(state, player);

    // The new radius reaches the view with the publisher update it makes due.
    if (isClientSideGeneration(owner, owner.getLevelFor(player)))
        return;
    updateInRadiusChunks(state, streamRadius(state, owner.getLevelFor(player)), state.mComparatorChunkX,
                         state.mComparatorChunkZ);
    removeOutOfRadiusChunks(state, owner, player);
    pruneQueueOutOfRadius(state, state.mSendQueue, owner.getLevelFor(player), player.getRuntimeId());
    pruneQueueOutOfRadius(state, state.mReadyToSend, owner.getLevelFor(player), player.getRuntimeId());
    updateChunkSendingQueue(state, player, owner.getLevelFor(player));
}

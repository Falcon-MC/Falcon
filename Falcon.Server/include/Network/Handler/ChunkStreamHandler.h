#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Network/ChunkPacketCache.h"
#include "World/Level/ClientSideGeneration.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class Level;
class LevelChunk;
class PacketCodecContext;
class ServerNetworkHandler;
class ServerPlayer;

struct ChunkStreamState {
    std::unordered_set<int64_t> mInRadius;
    std::vector<int64_t> mSendQueue;
    std::vector<int64_t> mWaitingForLoad;
    std::vector<int64_t> mReadyToSend;
    int64_t mLastLoaderChunk = INT64_MAX;
    uint64_t mSendTick = UINT64_MAX;
    uint64_t mLoadTick = UINT64_MAX;
    uint64_t mDestinationPriorityUntil = 0;
    unsigned mSendsThisTick = 0;
    int32_t mComparatorChunkX = 0;
    int32_t mComparatorChunkZ = 0;
    float mComparatorYaw = 0.0f;
    double mComparatorDirX = 0.0;
    double mComparatorDirZ = 0.0;
    // Radius granted to the client in ChunkRadiusUpdated, 0 until it asks. The client drops chunks beyond it,
    // so streaming further marks chunks as sent that the client never keeps.
    int32_t mRadius = 0;
    // Client side generation only.
    std::optional<uint32_t> mTerrainOriginWorld;
    std::unordered_set<int64_t> mTerrainRefresh;
    ClientSideGeneration::SavedChunkList mSavedChunks;
    // Chunks in the radius the server leaves to the client. They are sent anyway once something else on the
    // server builds them, and decided again whenever the view moves.
    std::vector<int64_t> mClientBuilt;
    size_t mClientBuiltCursor = 0;
    bool mPublished = false;
    // A teleport moves the view without waiting for the player to travel PUBLISHER_MOVE_THRESHOLD blocks.
    bool mForcePublisherMove = false;
    bool mChunkSentSinceUpdate = false;
    std::chrono::steady_clock::time_point mLastChunkSent;
    Vector3i mPublisherPosition;
    uint32_t mPublisherRadius = 0;
};

/**
 * Streams chunks to one player: tracks which chunks are in view distance, requests missing
 * ones from the level and sends them in view-priority order as they become ready.
 */
class ChunkStreamHandler {
public:
    static constexpr int32_t FIELD_OF_VIEW_DEGREES = 70;
    // with many players online; fewer players are each sent more
    static constexpr unsigned MAX_SENDS_PER_TICK = 16;
    // pending outbound bytes before more chunks are encoded for this player, with many players online
    static constexpr size_t MAX_QUEUED_CHUNK_BYTES = 256 * 1024;
    // chunks sent per tick by every player together
    static constexpr unsigned TOTAL_SENDS_PER_TICK = 512;
    // sent chunks the PlayStatus PlayerSpawn waits for
    static constexpr size_t SPAWN_CHUNK_COUNT = 56;
    // players joining together whose spawn chunks fill a tick: fewer leave room for the others
    static constexpr size_t JOIN_BURST_PLAYERS = TOTAL_SENDS_PER_TICK / SPAWN_CHUNK_COUNT;
    static constexpr unsigned JOIN_BURST_SENDS_PER_TICK = 2;

    static void tick(ServerNetworkHandler &owner, ServerPlayer &player);

    static int32_t streamRadius(const ChunkStreamState &state, const Level &level);

    // chunks one player is sent per tick, between MAX_SENDS_PER_TICK and more when few players are online
    static unsigned getSendsPerTick(ServerNetworkHandler &owner);

    // the chunks a player starting at this place is sent before it can spawn, in the same order
    static std::vector<int64_t> spawnChunks(int32_t chunkX, int32_t chunkZ, float yaw, int32_t radius);

    // the chunks this player's next send would pick, in its order; changes nothing
    static void peekNextSends(ServerNetworkHandler &owner, ServerPlayer &player, std::vector<int64_t> &out);

    // what a cached chunk packet stays valid for; main thread
    static ChunkPacketCache::Stamp chunkStamp(ServerNetworkHandler &owner, Level &level, int32_t chunkX,
                                              int32_t chunkZ);

    // the biomes of a chunk alone: the client asks for its sections in SubChunkRequestPacket; main thread
    static std::string writeChunkAnchorPacket(const LevelChunk &chunk, int32_t dimension,
                                              const PacketCodecContext &context);

    // a LevelChunk packet as sent, header included; reads only its arguments: any thread
    static std::string writeChunkPacket(int32_t chunkX, int32_t chunkZ, int32_t dimension, uint32_t subChunks,
                                        std::string data, const PacketCodecContext &context);

    static void handleTeleport(ServerNetworkHandler &owner, ServerPlayer &player);

    static unsigned admitQueuedChunks(ServerNetworkHandler &owner, ServerPlayer &player, unsigned limit);

    static void handleViewDistanceChange(ServerNetworkHandler &owner, ServerPlayer &player);

    static void invalidateChunk(ServerPlayer &player, int64_t hash);

    /**
     * Whether a NetworkChunkPublisherUpdatePacket is due under client side generation: never within
     * PUBLISHER_DELAY_NANOSECONDS of the last chunk sent since the previous update, and then when the player moved
     * far enough, the radius changed or chunks wait to be listed.
     */
    static bool isPublisherUpdateDue(const ChunkStreamState &state, const Vector3i &position, uint32_t radius,
                                     std::chrono::steady_clock::time_point now);

    /**
     * Forgets the chunks still waiting to be sent for the current view. Under client side generation a teleport
     * drops them, since each one sent would push the publisher update and the view move back.
     */
    static void dropPendingChunks(ChunkStreamState &state);

    // actors and players a client hears about: 57 chunks around its own, not the streamed view
    // the offsets around the viewer chunk
    static bool isInActorRange(const Vector3f &viewer, const Vector3f &position);

    static bool isInActorChunkRange(int32_t viewerX, int32_t viewerZ, int32_t targetX, int32_t targetZ) {
        // the game table holds every offset with dx * dx + dz * dz <= 17
        const int64_t dx = (int64_t) targetX - viewerX;
        const int64_t dz = (int64_t) targetZ - viewerZ;
        return dx * dx + dz * dz <= 17;
    }

    // the streamed view covers the block, 46 blocks of margin
    //  against the publisher view of
    static bool isPositionRelevant(ServerPlayer &player, const Level &level, const Vector3i &position);

    static int64_t packChunk(int32_t chunkX, int32_t chunkZ);

    static int32_t unpackChunkX(int64_t hash);

    static int32_t unpackChunkZ(int64_t hash);
};

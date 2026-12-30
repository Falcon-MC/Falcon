#include "Network/Handler/SubChunkRequestHandler.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/Handler/SpawnDenyBlocks.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/SubChunkRequestPacket.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

void SubChunkRequestHandler::handleRequest(ServerNetworkHandler &owner, ServerPlayer &player,
                                           const SubChunkRequestPacket &packet) {
    Level &level = owner.getLevelFor(player);
    const NetworkIdentifier &id = player.getNetworkIdentifier();
    const ChunkStreamState &state = player.getChunkStreamState();
    const bool wrongDimension = packet.mDimension != level.getDimensionId();

    const PacketCodecContext &context = owner.getCodecContext(id);
    ChunkPacketCache &cache = owner.getChunkPacketCache();
    const uint64_t tick = owner.getChunkStreamTick();
    std::vector<ChunkPacketCache::RequestedSection> entries;
    entries.reserve(packet.mPositionOffsets.size());
    std::set<std::tuple<int32_t, int32_t, int32_t>> seen;
    // a column asked section by section reads its stored block actors once
    std::unordered_map<int64_t, std::vector<Tag>> storedBlockActors;
    std::vector<int64_t> bottoms;

    for (const Vector3i &offset: packet.mPositionOffsets) {
        if (!seen.emplace(offset.x, offset.y, offset.z).second)
            continue;

        auto &entry = entries.emplace_back();
        entry.mOffset = offset;

        if (wrongDimension) {
            entry.mError = SubChunkRequestResult::InvalidDimension;
            continue;
        }

        // client-chosen centre and offsets: sum in 64 bits, range-checked before narrowing
        const int64_t chunkX64 = (int64_t) packet.mSubChunkPosition.x + offset.x;
        const int64_t subChunkY64 = (int64_t) packet.mSubChunkPosition.y + offset.y;
        const int64_t chunkZ64 = (int64_t) packet.mSubChunkPosition.z + offset.z;
        const int64_t index64 = subChunkY64 - LevelChunk::LOWEST_SUB_CHUNK_Y;

        if (chunkX64 < INT32_MIN || chunkX64 > INT32_MAX || chunkZ64 < INT32_MIN || chunkZ64 > INT32_MAX || index64 < 0
            || index64 >= LevelChunk::SUB_CHUNK_COUNT) {
            entry.mError = SubChunkRequestResult::IndexOutOfBounds;
            continue;
        }

        const int32_t chunkX = (int32_t) chunkX64;
        const int32_t subChunkY = (int32_t) subChunkY64;
        const int32_t chunkZ = (int32_t) chunkZ64;
        const int index = (int) index64;

        // only chunks already in view: bounds the work per packet, no pulling unstreamed chunks (base finding, x-ray)
        const int64_t hash = ChunkStreamHandler::packChunk(chunkX, chunkZ);
        if (state.mInRadius.find(hash) == state.mInRadius.end()) {
            entry.mError = SubChunkRequestResult::ChunkNotFound;
            continue;
        }

        const LevelChunk *chunk = level.isChunkPopulated(chunkX, chunkZ) ? level.peekChunkPtr(chunkX, chunkZ) : nullptr;
        if (chunk == nullptr) {
            entry.mError = SubChunkRequestResult::ChunkNotFound;
            continue;
        }

        // the answer shows the client the real blocks again
        player.getShownBlocks().forgetSubChunk(hash, subChunkY);
        std::string blockEntities;
        if (!chunk->getSubChunk(index).isEmpty()) {
            BlockActorStore &blockActors = level.getBlockActors();
            if (blockActors.isChunkLoaded(chunkX, chunkZ)) {
                blockEntities = blockActors.encodeSubChunkNetwork(chunkX, subChunkY, chunkZ);
            } else {
                const auto stored = storedBlockActors.try_emplace(hash);
                if (stored.second)
                    stored.first->second = level.loadBlockEntities(chunkX, chunkZ);
                blockEntities = BlockActorStore::encodeNetworkForSection(stored.first->second, subChunkY);
            }
        }
        entry.mSection = cache.getSection(*chunk, index, context, blockEntities, tick);
        if (index == 0)
            bottoms.push_back(hash);
    }

    if (!context.getCodec().supports(SubChunkPacket::ID))
        return;

    std::span<const ChunkPacketCache::RequestedSection> remaining(entries);
    while (!remaining.empty()) {
        const size_t count = std::min(remaining.size(), (size_t) MAX_ENTRIES_PER_RESPONSE);
        const auto response =
                cache.getResponse(context, packet.mDimension, packet.mSubChunkPosition, remaining.first(count), tick);
        owner.getNetworkHandler().sendShared(id, response);
        remaining = remaining.subspan(count);
    }
    for (const int64_t column: bottoms)
        SpawnDenyBlocks::show(owner, player, ChunkStreamHandler::unpackChunkX(column),
                              ChunkStreamHandler::unpackChunkZ(column));
}

#include "Network/Handler/SubChunkRequestHandler.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Packets/SubChunkRequestPacket.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

    const int8_t HEIGHT_TOO_LOW = -1;
    const int8_t HEIGHT_TOO_HIGH = 16;

    // each column's height relative to this sub-chunk; -1/16 mean below/above;
    // all columns on one side: the protocol sends just the type, no 256-byte map
    std::string buildHeightMap(const std::vector<int32_t> &heights, int32_t baseY, HeightMapDataType &type) {
        bool allTooLow = true;
        bool allTooHigh = true;
        std::string values;
        values.resize(SubChunkData::HEIGHT_MAP_LENGTH, (char) (unsigned char) HEIGHT_TOO_LOW);

        for (size_t i = 0; i < heights.size(); i++) {
            const int32_t relative = heights[i] - baseY;
            int8_t stored;

            if (relative < 0) {
                stored = HEIGHT_TOO_LOW;
            } else if (relative > 15) {
                stored = HEIGHT_TOO_HIGH;
            } else {
                stored = (int8_t) relative;
            }

            if (stored != HEIGHT_TOO_LOW)
                allTooLow = false;
            if (stored != HEIGHT_TOO_HIGH)
                allTooHigh = false;

            values[i] = (char) (unsigned char) stored;
        }

        if (allTooLow) {
            type = HeightMapDataType::TooLow;
            return std::string();
        }

        if (allTooHigh) {
            type = HeightMapDataType::TooHigh;
            return std::string();
        }

        type = HeightMapDataType::HasData;
        return values;
    }

    // consecutive sections of a column share the heights, usually entirely above or below them
    struct ColumnHeights {
        const std::vector<int32_t> *mHeights = nullptr;
        int32_t mLowest = 0;
        int32_t mHighest = 0;

        void set(const std::vector<int32_t> &heights) {
            const auto bounds = std::minmax_element(heights.begin(), heights.end());
            mHeights = &heights;
            mLowest = *bounds.first;
            mHighest = *bounds.second;
        }

        std::string build(int32_t baseY, HeightMapDataType &type) const {
            if (mHighest < baseY) {
                type = HeightMapDataType::TooLow;
                return std::string();
            }
            if (mLowest >= baseY + 16) {
                type = HeightMapDataType::TooHigh;
                return std::string();
            }
            return buildHeightMap(*mHeights, baseY, type);
        }
    };

}

void SubChunkRequestHandler::handleRequest(ServerNetworkHandler &owner, ServerPlayer &player,
                                           const SubChunkRequestPacket &packet) {
    Level &level = owner.getLevelFor(player);
    const NetworkIdentifier &id = player.getNetworkIdentifier();
    const ChunkStreamState &state = player.getChunkStreamState();
    const bool wrongDimension = packet.mDimension != level.getDimensionId();

    // the game batches every pending sub-chunk of a frame into one request, uncapped: only repeats are dropped,
    // the view radius bounds the rest
    std::vector<SubChunkData> entries;
    entries.reserve(packet.mPositionOffsets.size());
    std::set<std::tuple<int32_t, int32_t, int32_t>> seen;
    // a column asked section by section reads its stored block actors once
    std::unordered_map<int64_t, std::vector<Tag>> storedBlockActors;

    const auto *blockIds = owner.getCodecContext(id).getBlockNetworkIds();
    const LevelChunk *previous = nullptr;
    ColumnHeights light;
    ColumnHeights render;
    for (const Vector3i &offset: packet.mPositionOffsets) {
        if (!seen.emplace(offset.x, offset.y, offset.z).second)
            continue;

        SubChunkData entry;
        entry.mPosition = offset;

        if (wrongDimension) {
            entry.mResult = SubChunkRequestResult::InvalidDimension;
            entry.mHeightMapType = HeightMapDataType::NoData;
            entry.mRenderHeightMapType = entry.mHeightMapType;
            entries.push_back(std::move(entry));
            continue;
        }

        // client-chosen centre and offsets: sum in 64 bits, range-checked before narrowing
        const int64_t chunkX64 = (int64_t) packet.mSubChunkPosition.x + offset.x;
        const int64_t subChunkY64 = (int64_t) packet.mSubChunkPosition.y + offset.y;
        const int64_t chunkZ64 = (int64_t) packet.mSubChunkPosition.z + offset.z;
        const int64_t index64 = subChunkY64 - LevelChunk::LOWEST_SUB_CHUNK_Y;

        if (chunkX64 < INT32_MIN || chunkX64 > INT32_MAX || chunkZ64 < INT32_MIN || chunkZ64 > INT32_MAX || index64 < 0
            || index64 >= LevelChunk::SUB_CHUNK_COUNT) {
            entry.mResult = SubChunkRequestResult::IndexOutOfBounds;
            entry.mHeightMapType = HeightMapDataType::NoData;
            entry.mRenderHeightMapType = entry.mHeightMapType;
            entries.push_back(std::move(entry));
            continue;
        }

        const int32_t chunkX = (int32_t) chunkX64;
        const int32_t subChunkY = (int32_t) subChunkY64;
        const int32_t chunkZ = (int32_t) chunkZ64;
        const int index = (int) index64;

        // only chunks already in view: bounds the work per packet, no pulling unstreamed chunks (base finding, x-ray)
        if (state.mInRadius.find(ChunkStreamHandler::packChunk(chunkX, chunkZ)) == state.mInRadius.end()) {
            entry.mResult = SubChunkRequestResult::ChunkNotFound;
            entry.mHeightMapType = HeightMapDataType::NoData;
            entry.mRenderHeightMapType = entry.mHeightMapType;
            entries.push_back(std::move(entry));
            continue;
        }

        const LevelChunk *chunk = level.isChunkPopulated(chunkX, chunkZ) ? level.peekChunkPtr(chunkX, chunkZ) : nullptr;
        if (chunk == nullptr) {
            entry.mResult = SubChunkRequestResult::ChunkNotFound;
            entry.mHeightMapType = HeightMapDataType::NoData;
            entry.mRenderHeightMapType = entry.mHeightMapType;
            entries.push_back(std::move(entry));
            continue;
        }

        // the answer shows the client the real blocks again
        player.getShownBlocks().forgetSubChunk(ChunkStreamHandler::packChunk(chunkX, chunkZ), subChunkY);
        const int32_t baseY = LevelChunk::MIN_Y + index * 16;
        if (previous != chunk) {
            previous = chunk;
            const LevelChunkSkyHeights &heights = chunk->getSkyHeights();
            light.set(heights.mLight);
            render.set(heights.mRender);
        }
        entry.mHeightMapData = light.build(baseY, entry.mHeightMapType);
        entry.mRenderHeightMapData = render.build(baseY, entry.mRenderHeightMapType);

        if (chunk->getSubChunk(index).isEmpty()) {
            entry.mResult = SubChunkRequestResult::SuccessAllAir;
            entries.push_back(std::move(entry));
            continue;
        }

        BlockActorStore &blockActors = level.getBlockActors();
        std::string blockEntities;
        if (blockActors.isChunkLoaded(chunkX, chunkZ)) {
            blockEntities = blockActors.encodeSubChunkNetwork(chunkX, subChunkY, chunkZ);
        } else {
            const auto stored = storedBlockActors.try_emplace(ChunkStreamHandler::packChunk(chunkX, chunkZ));
            if (stored.second)
                stored.first->second = level.loadBlockEntities(chunkX, chunkZ);
            blockEntities = BlockActorStore::encodeNetworkForSection(stored.first->second, subChunkY);
        }

        entry.mResult = SubChunkRequestResult::Success;
        entry.mHasData = true;
        entry.mData = (blockIds == nullptr ? chunk->encodeSubChunkNetwork(index)
                                           : chunk->encodeSubChunkNetwork(index, *blockIds))
                      + blockEntities;
        entries.push_back(std::move(entry));
    }

    // large requests split over several packets to bound each one
    for (size_t sent = 0; sent < entries.size(); sent += MAX_ENTRIES_PER_RESPONSE) {
        const size_t end = std::min(entries.size(), sent + (size_t) MAX_ENTRIES_PER_RESPONSE);

        SubChunkPacket response;
        response.mCacheEnabled = false;
        response.mDimension = packet.mDimension;
        response.mCenterPosition = packet.mSubChunkPosition;
        response.mSubChunks.assign(std::make_move_iterator(entries.begin() + (std::ptrdiff_t) sent),
                                   std::make_move_iterator(entries.begin() + (std::ptrdiff_t) end));

        owner.getNetworkHandler().send(id, response, owner.getCodecContext());
    }
}

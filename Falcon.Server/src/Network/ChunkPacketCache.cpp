#include "Network/ChunkPacketCache.h"

#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <algorithm>

size_t ChunkPacketCache::KeyHasher::operator()(const Key &key) const {
    size_t hash = std::hash<const void *>()(key.mLevel);
    hash = hash * 31 + std::hash<int64_t>()(key.mChunk);
    return hash * 31 + std::hash<const void *>()(key.mContext);
}

std::shared_ptr<const SharedPacket> ChunkPacketCache::get(const Key &key, const Stamp &stamp, uint64_t tick,
                                                          const std::function<std::string()> &encode) {
    Entry &entry = mEntries[key];
    entry.mLastUsed = tick;
    if (entry.mPacket == nullptr || !(entry.mStamp == stamp)) {
        entry.mStamp = stamp;
        entry.mPacket = std::make_shared<const SharedPacket>(encode());
    }
    return entry.mPacket;
}

bool ChunkPacketCache::contains(const Key &key, const Stamp &stamp) const {
    const auto found = mEntries.find(key);
    return found != mEntries.end() && found->second.mPacket != nullptr && found->second.mStamp == stamp;
}

void ChunkPacketCache::put(const Key &key, const Stamp &stamp, uint64_t tick, std::string encoded) {
    Entry &entry = mEntries[key];
    entry.mLastUsed = tick;
    entry.mStamp = stamp;
    entry.mPacket = std::make_shared<const SharedPacket>(std::move(encoded));
}

void ChunkPacketCache::expire(uint64_t tick) {
    std::erase_if(mSections, [&](const auto &item) {
        if (tick - item.second.mLastUsed <= EXPIRY_TICKS)
            return false;
        mSectionBytes -= item.second.mBytes;
        return true;
    });
    std::erase_if(mResponses, [&](const auto &item) {
        if (tick - item.second.mLastUsed <= EXPIRY_TICKS)
            return false;
        mResponseBytes -= item.second.mBytes;
        return true;
    });
    for (auto it = mEntries.begin(); it != mEntries.end();) {
        if (tick - it->second.mLastUsed > EXPIRY_TICKS)
            it = mEntries.erase(it);
        else
            ++it;
    }
}

size_t ChunkPacketCache::SectionHasher::operator()(const SectionKey &key) const {
    size_t hash = std::hash<uint64_t>()(key.mInstance);
    hash = hash * 31 + (size_t) key.mIndex;
    return hash * 31 + std::hash<const void *>()(key.mContext);
}

namespace {
    std::string heightMap(const std::vector<int32_t> &heights, int32_t lowest, int32_t highest, int32_t baseY,
                          HeightMapDataType &type) {
        if (highest < baseY) {
            type = HeightMapDataType::TooLow;
            return {};
        }
        if (lowest >= baseY + 16) {
            type = HeightMapDataType::TooHigh;
            return {};
        }

        // -1 and 16 mark columns below and above this section
        type = HeightMapDataType::HasData;
        std::string values(heights.size(), 0);
        for (size_t i = 0; i < heights.size(); ++i)
            values[i] = (char) (unsigned char) std::clamp<int32_t>(heights[i] - baseY, -1, 16);
        return values;
    }
}

std::shared_ptr<const ChunkPacketCache::Section> ChunkPacketCache::getSection(
        const LevelChunk &chunk, int index, const PacketCodecContext &context, const std::string &actors,
        uint64_t tick) {
    const SectionKey key{chunk.getNetworkInstance(), index, &context};
    const auto *ids = context.getBlockNetworkIds();
    const uint32_t revision = chunk.getNetworkRevision();
    const auto found = mSections.find(key);
    if (found != mSections.end()) {
        SectionEntry &entry = found->second;
        // actor edits need not touch the chunk revision, their exact bytes already end the payload
        if (entry.mRevision == revision && entry.mBlockIds == ids && entry.mActorBytes == actors.size()
            && entry.mSection->mData.mData.ends_with(actors)) {
            entry.mLastUsed = tick;
            return entry.mSection;
        }
        mSectionBytes -= entry.mBytes;
        mSections.erase(found);
    }

    auto section = std::make_shared<Section>();
    SubChunkData &data = section->mData;
    const LevelChunkSkyHeights &heights = chunk.getSkyHeights();
    const int32_t baseY = LevelChunk::MIN_Y + index * 16;
    data.mHeightMapData = heightMap(heights.mLight, heights.mLightMin, heights.mLightMax, baseY, data.mHeightMapType);
    data.mRenderHeightMapData = heightMap(heights.mRender, heights.mRenderMin, heights.mRenderMax, baseY,
                                          data.mRenderHeightMapType);
    if (chunk.getSubChunk(index).isEmpty()) {
        data.mResult = SubChunkRequestResult::SuccessAllAir;
    } else {
        data.mResult = SubChunkRequestResult::Success;
        data.mHasData = true;
        const std::string &blocks = ids == nullptr ? chunk.encodeSubChunkNetwork(index)
                                                   : chunk.encodeSubChunkNetwork(index, *ids);
        data.mData.reserve(blocks.size() + actors.size());
        data.mData.append(blocks).append(actors);
    }

    const size_t bytes = sizeof(SectionKey) + sizeof(SectionEntry) + sizeof(Section) + data.mData.capacity()
                         + data.mHeightMapData.capacity() + data.mRenderHeightMapData.capacity();
    if (bytes <= MAX_SECTION_BYTES - mSectionBytes) {
        section->mSerial = mNextSerial++;
        mSections.emplace(key, SectionEntry{ids, section, tick, revision, actors.size(), bytes});
        mSectionBytes += bytes;
    }
    return section;
}

std::shared_ptr<const SharedPacket> ChunkPacketCache::getResponse(const PacketCodecContext &context, int32_t dimension,
                                                                  const Vector3i &center,
                                                                  std::span<const RequestedSection> entries,
                                                                  uint64_t tick) {
    // only a matching ordered batch can share framing and compression
    BinaryStream key;
    key.putVarInt(context.getCodec().getProtocolVersion());
    key.putVarInt(dimension);
    key.putVector3i(center);
    bool reusable = !entries.empty();
    for (const RequestedSection &entry: entries) {
        if (!entry.mSection || !entry.mSection->mSerial) {
            reusable = false;
            break;
        }
        key.putVector3i(entry.mOffset);
        key.putUnsignedVarLong(entry.mSection->mSerial);
    }
    if (reusable) {
        const auto found = mResponses.find(key.getBuffer());
        if (found != mResponses.end()) {
            found->second.mLastUsed = tick;
            return found->second.mPacket;
        }
    }

    SubChunkPacket response;
    response.mDimension = dimension;
    response.mCenterPosition = center;
    response.mSubChunks.reserve(entries.size());
    for (const RequestedSection &entry: entries) {
        if (entry.mSection)
            response.mSubChunks.push_back(entry.mSection->mData);
        else
            response.mSubChunks.emplace_back().mResult = entry.mError;
        response.mSubChunks.back().mPosition = entry.mOffset;
    }
    BinaryStream stream;
    response.writeWithHeader(stream, context);
    auto packet = std::make_shared<const SharedPacket>(stream.getBuffer());
    const size_t bytes = sizeof(ResponseEntry) + sizeof(SharedPacket) + key.getBuffer().size()
                         + packet->getBatch().capacity();
    if (reusable && bytes <= MAX_RESPONSE_BYTES - mResponseBytes) {
        mResponses.emplace(key.getBuffer(), ResponseEntry{packet, tick, bytes});
        mResponseBytes += bytes;
    }
    return packet;
}

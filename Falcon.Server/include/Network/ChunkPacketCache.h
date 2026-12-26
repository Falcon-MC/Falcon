#pragma once

#include "Network/SharedPacket.h"
#include "Protocol/Types/SubChunkData.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

class BlockNetworkIdMap;
class LevelChunk;
class PacketCodecContext;

// LevelChunk packets shared by every player sent the same chunk revision; main thread only
class ChunkPacketCache {
public:
    struct Key {
        const void *mLevel;
        int64_t mChunk;
        const void *mContext;

        bool operator==(const Key &other) const {
            return mLevel == other.mLevel && mChunk == other.mChunk && mContext == other.mContext;
        }
    };

    struct Stamp {
        uint64_t mInstance = 0;
        uint32_t mRevision = 0;
        std::string mBlockActors;
        bool mAnchor = false;

        bool operator==(const Stamp &other) const {
            return mInstance == other.mInstance && mRevision == other.mRevision
                   && mAnchor == other.mAnchor && mBlockActors == other.mBlockActors;
        }
    };

    // a join burst asks for the same chunks within a few seconds
    static const uint64_t EXPIRY_TICKS = 100;

    // encode runs only when the stamp changed since the last send of this key
    std::shared_ptr<const SharedPacket> get(const Key &key, const Stamp &stamp, uint64_t tick,
                                            const std::function<std::string()> &encode);

    bool contains(const Key &key, const Stamp &stamp) const;

    // an encoding made ahead of its send; get() hands it out while the stamp still matches
    void put(const Key &key, const Stamp &stamp, uint64_t tick, std::string encoded);

    struct Section {
        SubChunkData mData;
        uint64_t mSerial = 0;
    };

    struct RequestedSection {
        Vector3i mOffset;
        std::shared_ptr<const Section> mSection;
        SubChunkRequestResult mError = SubChunkRequestResult::Undefined;
    };

    static constexpr size_t MAX_SECTION_BYTES = 32 * 1024 * 1024;
    // framed bytes before the network thread compresses them per algorithm
    static constexpr size_t MAX_RESPONSE_BYTES = 16 * 1024 * 1024;

    std::shared_ptr<const Section> getSection(const LevelChunk &chunk, int index, const PacketCodecContext &context,
                                              const std::string &actors, uint64_t tick);

    std::shared_ptr<const SharedPacket> getResponse(const PacketCodecContext &context, int32_t dimension,
                                                    const Vector3i &center, std::span<const RequestedSection> entries,
                                                    uint64_t tick);

    size_t sectionBytes() const {
        return mSectionBytes;
    }

    size_t responseBytes() const {
        return mResponseBytes;
    }

    void expire(uint64_t tick);

    size_t size() const {
        return mEntries.size();
    }

private:
    struct KeyHasher {
        size_t operator()(const Key &key) const;
    };

    struct Entry {
        Stamp mStamp;
        std::shared_ptr<const SharedPacket> mPacket;
        uint64_t mLastUsed = 0;
    };

    struct SectionKey {
        uint64_t mInstance;
        int mIndex;
        const PacketCodecContext *mContext;

        bool operator==(const SectionKey &) const = default;
    };

    struct SectionHasher {
        size_t operator()(const SectionKey &key) const;
    };

    struct SectionEntry {
        const BlockNetworkIdMap *mBlockIds;
        std::shared_ptr<const Section> mSection;
        uint64_t mLastUsed;
        uint32_t mRevision;
        size_t mActorBytes;
        size_t mBytes;
    };

    struct ResponseEntry {
        std::shared_ptr<const SharedPacket> mPacket;
        uint64_t mLastUsed;
        size_t mBytes;
    };

    std::unordered_map<Key, Entry, KeyHasher> mEntries;
    std::unordered_map<SectionKey, SectionEntry, SectionHasher> mSections;
    std::unordered_map<std::string, ResponseEntry> mResponses;
    uint64_t mNextSerial = 1;
    size_t mSectionBytes = 0;
    size_t mResponseBytes = 0;
};

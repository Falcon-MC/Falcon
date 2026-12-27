#pragma once

#include "World/Level/Chunk/ChunkStructureBounds.h"
#include "World/Level/Chunk/LightStorage.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Chunk/SubChunk.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// fresh on construction and on every copy: a copy can diverge from its source
struct LevelChunkInstance {
    LevelChunkInstance() : mId(next()) {}

    LevelChunkInstance(const LevelChunkInstance &) : mId(next()) {}

    LevelChunkInstance &operator=(const LevelChunkInstance &) {
        mId = next();
        return *this;
    }

    static uint64_t next();

    uint64_t mId;
};

// one block a decoration changed; states interned (SubChunk::intern): compared by address
struct ChunkWrite {
    // x | z << 4 | (y - LevelChunk::MIN_Y) << 8 | layer << 17
    uint32_t mIndex = 0;
    const BlockState *mBefore = nullptr;
    const BlockState *mAfter = nullptr;
};

// never copied: a copy of a logged chunk is not logged
struct ChunkWriteLog {
    ChunkWriteLog() = default;

    ChunkWriteLog(const ChunkWriteLog &) {}

    ChunkWriteLog &operator=(const ChunkWriteLog &) {
        mWrites = nullptr;
        return *this;
    }

    std::vector<ChunkWrite> *mWrites = nullptr;
};

// the sections LevelChunk::encodeNetwork reads, copied on the main thread: any thread can encode it while the
// chunk changes
struct LevelChunkNetworkSnapshot {
    std::vector<SubChunk> mSections;

    // the same bytes as LevelChunk::encodeNetwork at the time of the copy
    std::string encode(const BlockNetworkIdMap *blockIds) const;

    size_t copiedBytes() const;
};

// the height the sky lights each column down to, [z][x]: one above the highest block that holds its light back
struct LevelChunkSkyHeights {
    std::vector<int32_t> mLight;
    // the same through water
    std::vector<int32_t> mRender;
    int32_t mLightMin = 0;
    int32_t mLightMax = 0;
    int32_t mRenderMin = 0;
    int32_t mRenderMax = 0;
};

// main thread once resident; workers only see copies; network encodings cached per sub-chunk
class LevelChunk {
public:
    static constexpr int SUB_CHUNK_COUNT = 24;
    static constexpr int LOWEST_SUB_CHUNK_Y = -4;
    static constexpr int MIN_Y = LOWEST_SUB_CHUNK_Y * 16;
    static constexpr int MAX_Y = MIN_Y + SUB_CHUNK_COUNT * 16 - 1;
    static constexpr uint8_t STORAGE_VERSION = 40;

    LevelChunk(int32_t x, int32_t z);

    int32_t getX() const {
        return mX;
    }

    int32_t getZ() const {
        return mZ;
    }

    bool isDirty() const {
        return mDirty;
    }

    void clearDirty() {
        mDirty = false;
    }

    void markDirty() {
        mDirty = true;
    }

    bool isPopulated() const {
        return mPopulated;
    }

    void setPopulated(bool populated) {
        mPopulated = populated;
    }

    // every setBlock from now on is appended to `writes`; nullptr stops
    void setWriteLog(std::vector<ChunkWrite> *writes) {
        mWriteLog.mWrites = writes;
    }

    const BlockState &getBlock(int x, int32_t y, int z) const;

    const BlockState &getBlock(int x, int32_t y, int z, int layer) const;

    void setBlock(int x, int32_t y, int z, const BlockState &state);

    void setBlock(int x, int32_t y, int z, int layer, const BlockState &state);

    // one vertical half-section in ascending order, null entries leave the block alone
    void setBlockColumn(int x, int32_t y, int z, const std::array<const BlockState *, 8> &states);

    void fillBlockLayer(int32_t y, const BlockState &state);

    void forEachBlock(const std::function<void(int32_t, int32_t, int32_t, const BlockState &)> &callback) const;

    void setBiome(uint32_t biomeId);

    uint32_t getBiome() const {
        return mBiomeId;
    }

    void setBiomeAt(int x, int32_t y, int z, uint32_t biomeId);

    void setGeneratedBiomes(int index, const std::array<uint32_t, SubChunk::BLOCK_COUNT> &biomes);

    void fillSubChunkBiome(int index, uint32_t biomeId);

    uint32_t getBiomeAt(int x, int32_t y, int z) const;

    void setColumnBiome(int x, int z, uint32_t biomeId);

    uint32_t getColumnBiome(int x, int z) const;

    std::string encodeNetwork(const BlockNetworkIdMap *blockIds = nullptr) const;

    // main thread only: unpacks a packed chunk
    LevelChunkNetworkSnapshot snapshotNetwork() const;

    // the copiedBytes of the snapshot snapshotNetwork would make, without making it; main thread only
    size_t snapshotNetworkBytes() const;

    const std::string &encodeNetworkAnchor() const;

    const std::string &encodeSubChunkNetwork(int index) const;

    // cached per translation; main thread only: filled here, cleared by setBlock without a lock
    const std::string &encodeSubChunkNetwork(int index, const BlockNetworkIdMap &blockIds) const;

    const LevelChunkSkyHeights &getSkyHeights() const;

    void invalidateNetworkCaches();

    // instance and revision together name one network encoding: a shared packet stays valid while both match
    uint64_t getNetworkInstance() const {
        return mInstance.mId;
    }

    uint32_t getNetworkRevision() const {
        return mNetworkRevision;
    }

    std::string encodeBiomes(int sectionCount) const;

    std::string encodeBiomesPersistent(int firstSection, int sectionCount) const;

    bool readBiomesPersistent(ReadOnlyBinaryStream &stream, int firstSection, int sectionCount);

    int getNetworkSubChunkCount() const;

    // writes through it skip the network revision: only for chunks not resident yet, like a storage load
    SubChunk &getSubChunk(int index) {
        _ensureUnpacked();
        mRandomTickDirtySections |= uint32_t{1} << index;
        mNetworkSubChunkCount = -1;
        return mSubChunks[index];
    }

    const SubChunk &getSubChunk(int index) const {
        _ensureUnpacked();
        return mSubChunks[index];
    }

    struct RandomTickSections {
        uint32_t mNonEmpty = 0;
        uint32_t mEligible = 0;
        uint16_t mFirstEligibleYMask = 0;
        uint8_t mNonEmptyCount = 0;
        // one-based draw among nonempty sections, UINT8_MAX when more than two sections can tick
        uint8_t mFirstDraw = 0;
        uint16_t mSecondEligibleYMask = 0;
        uint8_t mSecondDraw = 0;
    };

    void prefetchRandomTickSections() const {
        __builtin_prefetch(&mRandomTickSections);
    }

    RandomTickSections getRandomTickSections(bool (*mayTick)(const BlockState &)) const;

    static int subChunkIndexFor(int32_t y) {
        return (y - MIN_Y) >> 4;
    }

    static const int32_t UNKNOWN_HEIGHT = -32768;

    int32_t getHeight(int x, int z) const;

    void setHeight(int x, int z, int32_t height);

    bool hasHeight(int x, int z) const;

    int getSkyLight(int x, int32_t y, int z) const;

    void setSkyLight(int x, int32_t y, int z, int value);

    // value from each column's height up, 0 under it; heights are indexed (z << 4) | x
    void fillOpenSky(const std::array<int32_t, 256> &heights, uint8_t value);

    int getBlockLight(int x, int32_t y, int z) const;

    void setBlockLight(int x, int32_t y, int z, int value);

    bool hasSkyLight() const {
        _ensureUnpacked();
        return mSkyLight.isAllocated();
    }

    bool hasBlockLight() const {
        _ensureUnpacked();
        return mBlockLight.isAllocated();
    }

    bool hasHeightmap() const {
        return !mHeightmap.empty();
    }

    void clearSkyLight();

    void compactLight();

    void compactBiomes();
    void setDimension(DimensionType dimension);

    DimensionType getDimension() const {
        return mDimension;
    }

    int getFirstNetworkSubChunk() const {
        return mFirstNetworkSubChunk;
    }

    // sections and light into one compressed buffer: most loaded chunks are only kept for viewers; any read
    // or write unpacks it; main thread only, a copy stays packed
    void pack();

    bool isPacked() const {
        return mPacked;
    }

    // read or written since the last call: the packer leaves busy chunks alone
    bool consumeAccessed();

    // the PendingTicks record (LevelDB tag '3') saved with the chunk; empty when no tick waits
    const std::string &getPendingTicks() const {
        return mPendingTicks;
    }

    void setPendingTicks(std::string record) {
        mPendingTicks = std::move(record);
    }

    // the RandomTicks record (tag ':') of the second queue
    const std::string &getRandomTicks() const {
        return mRandomTicks;
    }

    void setRandomTicks(std::string record) {
        mRandomTicks = std::move(record);
    }

    // the script named ticks (tag 'z'); empty when none waits
    const std::string &getNamedTicks() const {
        return mNamedTicks;
    }

    void setNamedTicks(std::string record) {
        mNamedTicks = std::move(record);
    }

    // the structures post processed into the chunk (tag 'w'); written by the decoration that populates it
    ChunkStructureBounds &getStructureBounds() {
        return mStructureBounds;
    }

    const ChunkStructureBounds &getStructureBounds() const {
        return mStructureBounds;
    }

    // saved by Falcon before data version 2: its flowing blocks are rewritten on load
    bool needsLiquidMigration() const {
        return mNeedsLiquidMigration;
    }

    void setNeedsLiquidMigration(bool needed) {
        mNeedsLiquidMigration = needed;
    }

private:
    void _invalidatePrimaryBlockWrite(int index);

    void _ensureUnpacked() const {
        mAccessed = true;
        if (mPacked)
            _unpack();
    }

    void _unpack() const;

    int32_t mX;
    int32_t mZ;
    uint32_t mBiomeId;
    DimensionType mDimension = DimensionType::Overworld;
    int mFirstNetworkSubChunk = 0;
    int mNetworkSubChunkLimit = SUB_CHUNK_COUNT;
    mutable int mNetworkSubChunkCount = -1;
    bool mDirty;
    bool mPopulated = false;
    std::string mPendingTicks;
    std::string mRandomTicks;
    std::string mNamedTicks;
    ChunkStructureBounds mStructureBounds;
    bool mNeedsLiquidMigration = false;
    ChunkWriteLog mWriteLog;
    // mutable: const reads unpack a packed chunk first
    mutable std::vector<SubChunk> mSubChunks;
    mutable RandomTickSections mRandomTickSections;
    mutable uint32_t mRandomTickDirtySections = (uint32_t{1} << SUB_CHUNK_COUNT) - 1;
    std::vector<int16_t> mHeightmap;
    mutable LightStorage mSkyLight;
    mutable LightStorage mBlockLight;
    mutable std::string mPackedData;
    mutable bool mPacked = false;
    mutable bool mAccessed = false;
    mutable std::vector<std::string> mSubChunkNetworkCache;
    mutable std::vector<uint8_t> mSubChunkNetworkValid;
    mutable std::unordered_map<const BlockNetworkIdMap *, std::vector<std::string>> mTranslatedSubChunkCache;
    mutable LevelChunkSkyHeights mSkyHeightsCache;
    mutable std::string mNetworkAnchorCache;
    mutable bool mSkyHeightsValid = false;
    mutable bool mNetworkAnchorValid = false;
    LevelChunkInstance mInstance;
    uint32_t mNetworkRevision = 0;
};

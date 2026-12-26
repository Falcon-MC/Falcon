#pragma once

#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/GeneratedBlockChange.h"

#include <array>
#include <cstdint>
#include <memory_resource>
#include <unordered_map>
#include <vector>

class Level;
class LevelChunk;

class BlockManager {
public:
    explicit BlockManager(Level &level);

    // the nine chunks stay in the scratch level until this rule pass has finished
    struct RuleReads {
        std::array<const LevelChunk *, 9> mChunks{};
        // fold horizontal positions every 32 blocks. A collision only adds a map lookup.
        std::array<uint64_t, 6144> mWritten{};
        int32_t mX = 0;
        int32_t mZ = 0;
        int32_t mTop = -65;
    };

    BlockManager(Level &level, std::pmr::memory_resource &storage, RuleReads &reads, int32_t x, int32_t z);

    virtual ~BlockManager() = default;

    const BlockState &getBlockAt(int32_t x, int32_t y, int32_t z);

    // the second block of the position, the water of a waterlogged block
    const BlockState &getExtraBlockAt(int32_t x, int32_t y, int32_t z);

    const BlockState *getCachedBlock(int32_t x, int32_t y, int32_t z, int32_t layer = 0) const;

    virtual void setBlockStateAt(int32_t x, int32_t y, int32_t z, const BlockState &state);

    bool onlyAirAbove(int32_t x, int32_t y, int32_t z, int32_t radius) const;

    // state must come from SubChunk::intern
    void setInternedOre(int32_t x, int32_t y, int32_t z, const BlockState &state);

    virtual void populateBeeNest(int32_t x, int32_t y, int32_t z, int32_t beeCount);

    virtual void storeGeneratedBlockActor(Tag data);

    void setExtraBlockAt(int32_t x, int32_t y, int32_t z, const BlockState &state);

    bool isCached(int32_t x, int32_t y, int32_t z) const;

    void merge(const BlockManager &other);

    void applySubChunkUpdate();

    void setOverflowSink(int32_t centerChunkX, int32_t centerChunkZ, std::vector<GeneratedBlockChange> *sink);

    void readPendingFrom(const BlockManager *pending) {
        mPending = pending;
    }

    int32_t getHeightAt(int32_t x, int32_t z);

    Level &getLevel() const {
        return *mLevel;
    }

    static int64_t hashXYZ(int32_t x, int32_t y, int32_t z);

protected:
    const BlockState &_getBlockAt(int32_t x, int32_t y, int32_t z, int32_t layer);

    void _markWritten(int64_t key);

    RuleReads *mReads = nullptr;
    Level *mLevel;
    // keyed by hashXYZ, layer in the lowest bit; states interned (SubChunk::intern): recording copies no state,
    // placing finds the palette entry by address
    std::pmr::unordered_map<int64_t, const BlockState *> mPlaces;
    std::vector<GeneratedBlockChange> *mOverflowSink = nullptr;
    const BlockManager *mPending = nullptr;
    int32_t mCenterChunkX = 0;
    int32_t mCenterChunkZ = 0;
};

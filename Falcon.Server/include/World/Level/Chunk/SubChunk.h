#pragma once

#include "World/Level/Chunk/PaletteIndices.h"
#include "Core/Utility/BinaryStream.h"
#include "World/Level/Block/BlockState.h"
#include "Protocol/Types/BlockNetworkIdMap.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// layer 1 (waterlogging) allocated lazily
class SubChunk {
public:
    static const int BLOCK_COUNT = 4096;
    static const uint8_t STORAGE_VERSION = 9;
    static const uint8_t LAYER_COUNT = 2;
    // one-byte biome section: same as the section below
    static const uint8_t BIOME_COPY_PREVIOUS = 0xff;

    explicit SubChunk(int8_t y);

    // lives as long as the process; sections hold these: a state passed back by address is found in a
    // palette without comparing
    static const BlockState *intern(const BlockState &state);

    int8_t getY() const {
        return mY;
    }

    const BlockState &getBlock(int x, int y, int z) const;

    const BlockState &getBlock(int x, int y, int z, int layer) const;

    void setBlock(int x, int y, int z, const BlockState &state);

    // one vertical half-section in ascending order, null entries leave the block alone
    void setBlockColumn(int x, int y, int z, const std::array<const BlockState *, 8> &states);

    void fillBlockLayer(int y, const BlockState &state);

    // a whole section of interned states in storage order, x then z then y, over an untouched one
    void setGeneratedBlocks(const std::array<const BlockState *, BLOCK_COUNT> &states);

    void setBlock(int x, int y, int z, int layer, const BlockState &state);

    bool isEmpty() const;

    bool isLayerEmpty(int layer) const;

    // heights indexed by x * 16 + z, false leaves the section for a direct scan
    bool tryUpdateSkyHeights(std::array<int32_t, 256> &heights, int32_t baseY, int32_t minY, size_t &remaining) const;

    int getHighestBlockY(int x, int z, int minY, int maxY) const;

    bool hasLightEmitter() const;

    bool hasDynamicShapes() const;

    // cached palette questions; each always comes with the same test
    enum class PaletteQuery : uint8_t { Water, DynamicLiquid, Shaped, Circuit, NetherPortal };

    // cached until a palette changes; a palette may keep unused states: true only means worth scanning
    bool paletteMatches(PaletteQuery query, bool (*matches)(const BlockState &)) const;

    bool mayHoldWater() const;

    bool hasRandomTickStates(bool (*mayTick)(const BlockState &)) const;

    uint16_t getRandomTickYMask() const {
        return mRandomTickYMask;
    }

    // After hasRandomTickStates, rejects known inert entries before dereferencing the palette.
    const BlockState *getPotentialRandomTickState(int x, int y, int z) const {
        if ((mRandomTickYMask & (1u << y)) == 0)
            return nullptr;

        const uint16_t index = mBlocks.empty() ? 0 : mBlocks[_index(x, y, z)];
        if (((mRandomTickPaletteMask >> (index & 63)) & 1) == 0)
            return nullptr;
        return mPalette[index];
    }

    uint32_t getBiome(int x, int y, int z) const;

    // a palette may keep unused biomes: true only means worth scanning
    bool mayHoldBiome(uint32_t biomeId) const;

    bool hasOneBiome() const { return mBiomes.empty(); }

    void setBiome(int x, int y, int z, uint32_t biomeId);

    void setGeneratedBiomes(const std::array<uint32_t, BLOCK_COUNT> &biomes);

    void fillBiome(uint32_t biomeId);

    // most sections end up holding a single biome: drops their index array
    void compactBiomes();

    void writeBiomes(BinaryStream &stream, bool persistent) const;

    // a section saved as a copy of the previous one takes previous's biomes
    bool readBiomes(ReadOnlyBinaryStream &stream, const SubChunk *previous);

    void writeNetwork(BinaryStream &stream, const BlockNetworkIdMap *blockIds = nullptr) const;

    // a copy written by another thread then only reads hashes already stored in its states
    void cacheStateHashes() const;

    // the memory a copy of this section holds: the object, its palettes and index words
    size_t copiedBytes() const;

    void writePersistent(BinaryStream &stream) const;

    // LevelChunk::pack() form; unpackRaw() restores it exactly
    void packRaw(std::string &out) const;

    bool unpackRaw(RawPack::Reader &in);

    bool readPersistent(ReadOnlyBinaryStream &stream);

private:
    friend class LevelStorage;

    // one load with the same storage settings, never shared between workers
    struct PaletteCache {
        struct Entry {
            std::string bytes;
            const BlockState *state = nullptr;
        };
        std::array<Entry, 16> entries;
        size_t size = 0;
    };

    bool _readPersistent(ReadOnlyBinaryStream &stream, PaletteCache *cache);

    static int _index(int x, int y, int z) {
        return (x << 8) | (z << 4) | y;
    }

    static int _bitsPerBlock(size_t paletteSize);

    void _writeStorage(BinaryStream &stream, bool persistent, const std::vector<const BlockState *> &palette,
                       const PaletteIndices &blocks, const BlockNetworkIdMap *blockIds) const;

    void _writeEmptyStorage(BinaryStream &stream, bool persistent, const BlockNetworkIdMap *blockIds) const;

    bool _readStorage(ReadOnlyBinaryStream &stream, std::vector<const BlockState *> &palette, PaletteIndices &blocks,
                      PaletteCache *cache);

    void _ensureLayer1();

    uint16_t _paletteIndexFor(const BlockState &state);

    uint16_t _paletteIndexForLayer1(const BlockState &state);

    uint16_t _biomePaletteIndexFor(uint32_t biomeId);

    int8_t mY;
    mutable uint16_t mRandomTickYMask = 0;
    // interned states: an entry costs a pointer
    std::vector<const BlockState *> mPalette;
    PaletteIndices mBlocks;
    mutable uint64_t mRandomTickPaletteMask = 0;
    std::vector<const BlockState *> mPalette2;
    PaletteIndices mBlocks2;
    std::vector<uint32_t> mBiomePalette;
    PaletteIndices mBiomes;
    void _forgetPaletteQueries() const {
        mPaletteQueries[0] = -1;
        mPaletteQueries[1] = -1;
        mPaletteQueries[2] = -1;
        mPaletteQueries[3] = -1;
        mPaletteQueries[4] = -1;
        mEmptyCache = -1;
        mRandomTickPaletteValid = false;
    }

    // per PaletteQuery: -1 until asked, then whether a palette state matched
    mutable int8_t mPaletteQueries[5] = {-1, -1, -1, -1, -1};
    // -1 until isEmpty() runs, then its answer; it only changes with a palette or the second layer's blocks
    mutable int8_t mEmptyCache = -1;
    mutable bool mRandomTickPaletteValid = false;
};

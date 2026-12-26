#pragma once

#include "Core/NBT/Tag.h"
#include "World/Level/Chunk/ChunkStructureBounds.h"
#include "World/Level/Chunk/GeneratedBlockChange.h"
#include "World/Level/Level.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ChunkGenerator;
class LevelChunk;

// what one chunk's decoration changed in its 3x3, net per block; the same for every load order. Also what its
// structures changed: those only in the chunk itself
struct ChunkDecoration {
    // a ChunkWrite with its states numbered in mStates: thousands per decoration, thousands of decorations kept
    struct Write {
        uint32_t mIndex = 0;
        uint16_t mBefore = 0;
        uint16_t mAfter = 0;
    };

    // `write` at the end of the slot's writes, which stay in index order
    void add(size_t slot, const ChunkWrite &write);

    ChunkWrite get(size_t slot, size_t index) const {
        const Write &write = mWrites[slot][index];
        return {write.mIndex, mStates[write.mBefore], mStates[write.mAfter]};
    }

    // what the cache counts it as
    size_t bytes() const;

    // slot (dx + 1) * 3 + (dz + 1), sorted by ChunkWrite::mIndex
    std::array<std::vector<Write>, 9> mWrites;
    std::vector<const BlockState *> mStates;
    // anywhere in the 3x3, sorted by position
    std::vector<Tag> mBlockActors;
    // the decorated chunk's own: entities, structures, ticks
    std::vector<Tag> mEntities;
    ChunkStructureBounds mStructures;
    std::string mPendingTicks;
};

// shared by every worker: raw terrain, structures and decorations, all functions of the seed and the position only.
// The game places a chunk's structures once its 3x3 has terrain, and decorates a chunk only once its whole 3x3
// holds its structures, two neighbours in decorationClass order (measured in BDS worlds); here structures read
// the bare terrain, and a decoration reads its 3x3 with their structures and the writes of the earlier-class
// decorations around it, never those of its own class or later ones: a chunk is the same whatever order chunks
// are asked for in
class TerrainCache {
public:
    // a decoration reads the terrain of chunks up to 6 away from the chunks asked for; at view distance 32 a
    // spawn spiral generates each terrain about once with this many
    static constexpr size_t MAX_CACHED_CHUNKS = 8192;
    // about 45 KB each: what a decoration's writes take; evicted ones are decorated again, the same
    static constexpr size_t MAX_DECORATION_BYTES = (size_t) 128 << 20;
    // most chunks hold no structure: a few hundred bytes each, a village chunk tens of KB
    static constexpr size_t MAX_STRUCTURE_BYTES = (size_t) 32 << 20;

    using Decoration = std::function<void(Level &, LevelChunk &)>;

    // `decoration`: the generator's own when empty; one per cache, its decorations are kept
    explicit TerrainCache(const ChunkGenerator &generator, Decoration decoration = {});

    TerrainCache(const TerrainCache &) = delete;

    TerrainCache &operator=(const TerrainCache &) = delete;

    // in the order (z even, x even), (z even, x odd), (z odd, x odd), (z odd, x even): two chunks decorated
    // together by the game always resolve their overlap this way, whatever the load order
    static int32_t decorationClass(int32_t chunkX, int32_t chunkZ);

    // waits when another worker is generating the same chunk
    LevelChunk terrain(int32_t chunkX, int32_t chunkZ);

    // as terrain(), without the copy
    std::shared_ptr<const LevelChunk> sharedTerrain(int32_t chunkX, int32_t chunkZ);

    // builds the terrain unless it is cached or another worker is building it; never waits
    void prepareTerrain(int32_t chunkX, int32_t chunkZ);

    bool hasTerrain(int32_t chunkX, int32_t chunkZ);

    // drops every cached terrain, structure and decoration; what is in use stays alive until released
    void clear();

    uint64_t getTerrainGenerations() const {
        return mTerrainGenerations.load();
    }

    uint64_t getDecorationCount() const {
        return mDecorationCount.load();
    }

    const ChunkGenerator &getGenerator() const {
        return mGenerator;
    }

    const Decoration &getDecoration() const {
        return mDecoration;
    }

    // true: the caller places the chunk's structures and stores them; false: `found` holds them, waited for when
    // another worker is placing them: they only ever wait on terrain, never in a circle
    bool claimStructures(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> &found);

    // null only releases the claim
    void storeStructures(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> structures);

    std::shared_ptr<const ChunkDecoration> findDecoration(int32_t chunkX, int32_t chunkZ);

    // true: the caller decorates the chunk and stores it; false: `found` holds it, another worker's, or is null
    // when another worker is still decorating it and `wait` is false
    bool claimDecoration(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> &found, bool wait);

    // a null decoration only releases the claim
    void storeDecoration(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> decoration);

    // until a decoration is stored, at most `timeout`
    void awaitDecoration(std::chrono::milliseconds timeout);

    // a value one chunk of a structure start fixes for the whole start, as the game keeps it in the piece every
    // chunk shares; in memory only, as in the game: temple starts and pieces are only ever built by createStart,
    // never loaded
    bool findStartValue(const std::string &structure, int32_t startX, int32_t startZ, int32_t &value);

    // keeps the value stored first for the start and returns it
    int32_t storeStartValue(const std::string &structure, int32_t startX, int32_t startZ, int32_t value);

private:
    struct Entry {
        // shared and immutable once stored: a worker copies one out after releasing the lock
        std::shared_ptr<const LevelChunk> mTerrain;
        std::list<int64_t>::iterator mOrder;
    };

    struct DecorationEntry {
        std::shared_ptr<const ChunkDecoration> mDecoration;
        std::list<int64_t>::iterator mOrder;
    };

    // decorations or structures, kept within a byte budget, the oldest used dropped first
    struct DecorationStore {
        std::unordered_map<int64_t, DecorationEntry> mEntries;
        std::list<int64_t> mOrder;
        size_t mBytes = 0;

        std::shared_ptr<const ChunkDecoration> find(int64_t key);

        // false when one is stored already
        bool store(int64_t key, std::shared_ptr<const ChunkDecoration> decoration, size_t maxBytes);

        void clear();
    };

    // releases the claim even when generation throws: waiting workers carry on
    struct GenerationClaim {
        TerrainCache &mCache;
        int64_t mKey;

        ~GenerationClaim();
    };

    static int64_t _packChunk(int32_t chunkX, int32_t chunkZ);

    std::shared_ptr<const LevelChunk> _get(int32_t chunkX, int32_t chunkZ, bool wait = true);

    const ChunkGenerator &mGenerator;
    const Decoration mDecoration;

    std::mutex mMutex;
    std::condition_variable mPublished;
    std::unordered_set<int64_t> mGenerating;
    std::unordered_map<int64_t, Entry> mChunks;
    std::list<int64_t> mOrder;

    std::unordered_set<int64_t> mPlacingStructures;
    std::condition_variable mStructuresPlaced;
    DecorationStore mStructures;

    std::unordered_set<int64_t> mDecorating;
    std::condition_variable mDecorated;
    DecorationStore mDecorations;

    std::atomic<uint64_t> mTerrainGenerations{0};
    std::atomic<uint64_t> mDecorationCount{0};

    std::mutex mStartMutex;
    std::map<std::tuple<std::string, int32_t, int32_t>, int32_t> mStartValues;
};

// per worker: a private scratch level holding a chunk and its neighbours, from the shared TerrainCache, while decorated
class GeneratorChunkSource {
public:
    GeneratorChunkSource(int64_t seed, DimensionType dimension, TerrainCache &cache);

    GeneratorChunkSource(const GeneratorChunkSource &) = delete;

    GeneratorChunkSource &operator=(const GeneratorChunkSource &) = delete;

    // the chunk with every decoration reaching it: its terrain and its structures, then the decorations of its 3x3
    // in decorationClass order; `blockActors` and `entities`: what they placed in it; `skipped`: bit
    // (dx + 1) * 3 + (dz + 1) set leaves out that neighbour's decoration
    LevelChunk generate(int32_t chunkX, int32_t chunkZ, std::vector<Tag> &blockActors, std::vector<Tag> &entities,
                        uint16_t skipped = 0);

    // as generate(), onto `chunk` in place of the terrain: a resident chunk never decorated
    void populate(LevelChunk &chunk, std::vector<Tag> &blockActors, std::vector<Tag> &entities, uint16_t skipped = 0);

    // what generating the chunk needs and no cache holds yet, terrain first then decorations by class: work
    // other workers can take ahead
    struct Need {
        int32_t mX;
        int32_t mZ;
        bool mDecoration;
    };

    std::vector<Need> missing(int32_t chunkX, int32_t chunkZ);

    // one need of another worker's chunk; skipped when a worker already builds it; false: a decoration whose
    // earlier ones other workers are still building, to try again later
    bool prepare(const Need &need);

    std::shared_ptr<const ChunkDecoration> decoration(int32_t chunkX, int32_t chunkZ) {
        return _decoration(chunkX, chunkZ, true);
    }

    // what the chunk's structures changed in it, placed on its bare terrain
    std::shared_ptr<const ChunkDecoration> structures(int32_t chunkX, int32_t chunkZ);

    // the decoration's writes in `slot`, each placed only if the block is still the one the decoration saw:
    // the first of one class wins
    static void apply(LevelChunk &chunk, const ChunkDecoration &decoration, size_t slot);

private:
    struct Earlier {
        int32_t mX;
        int32_t mZ;
        std::shared_ptr<const ChunkDecoration> mDecoration;
    };

    // null when `wait` is false and another worker is decorating it
    std::shared_ptr<const ChunkDecoration> _decoration(int32_t chunkX, int32_t chunkZ, bool wait);

    // each one's decoration in application order; those other workers are decorating come last: this worker
    // decorates the free ones meanwhile
    void _resolve(std::vector<Earlier> &chunks);

    std::vector<Earlier> _earlier(int32_t chunkX, int32_t chunkZ);

    // the decorations reaching the chunk in their application order
    std::vector<Earlier> _around(int32_t chunkX, int32_t chunkZ);

    std::shared_ptr<const ChunkDecoration> _decorate(int32_t chunkX, int32_t chunkZ,
                                                     const std::vector<Earlier> &earlier);

    std::shared_ptr<const ChunkDecoration> _placeStructures(int32_t chunkX, int32_t chunkZ);

    // stages the 3x3 around the chunk in the scratch level, each from `chunkAt(x, z)`, the centre last; the write
    // logs record from then on; unstaged when the returned guard goes
    struct Staged;
    std::unique_ptr<Staged> _stage(int32_t chunkX, int32_t chunkZ,
                                   const std::function<LevelChunk(int32_t, int32_t)> &chunkAt);

    // what `staged` changed, net per block: every slot, or the centre's alone
    std::shared_ptr<ChunkDecoration> _collect(Staged &staged, bool centreOnly);

    void _finish(LevelChunk &chunk, std::vector<Tag> &blockActors, std::vector<Tag> &entities, uint16_t skipped);

    LevelChunk _copyTerrain(int32_t x, int32_t z);

    Level mScratch;
    std::vector<LevelChunk> mSpareChunks;
    TerrainCache &mCache;
};

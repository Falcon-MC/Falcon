#include "World/Level/LevelGen/GeneratorChunkSource.h"

#include "Server/WorldGenMetrics.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/LightSystem.h"
#include "World/Level/TickRecord.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <tuple>
#include <utility>

namespace {
    int32_t slotOf(int32_t offsetX, int32_t offsetZ) {
        return (offsetX + 1) * 3 + (offsetZ + 1);
    }

    // decorationClass first; one class never overlaps itself but through a chunk two apart: x, then z
    bool appliesBefore(int32_t ax, int32_t az, int32_t bx, int32_t bz) {
        return std::make_tuple(TerrainCache::decorationClass(ax, az), ax, az)
               < std::make_tuple(TerrainCache::decorationClass(bx, bz), bx, bz);
    }

    void sortWrites(std::vector<ChunkWrite> &log) {
        if (log.size() < 256) {
            std::stable_sort(log.begin(), log.end(),
                             [](const ChunkWrite &a, const ChunkWrite &b) { return a.mIndex < b.mIndex; });
            return;
        }

        // two stable passes cover x, z, height and layer, preserving the order at each position
        std::array<size_t, 512> low{};
        std::array<size_t, 512> high{};
        for (const ChunkWrite &write: log) {
            ++low[write.mIndex & 511];
            ++high[write.mIndex >> 9];
        }
        size_t firstLow = 0;
        size_t firstHigh = 0;
        for (size_t i = 0; i < low.size(); ++i) {
            firstLow += low[i];
            firstHigh += high[i];
            low[i] = firstLow - low[i];
            high[i] = firstHigh - high[i];
        }
        thread_local std::vector<ChunkWrite> scratch;
        scratch.resize(log.size());
        for (const ChunkWrite &write: log)
            scratch[low[write.mIndex & 511]++] = write;
        for (const ChunkWrite &write: scratch)
            log[high[write.mIndex >> 9]++] = write;
    }

    // first before and last after of each block, in index order; a block put back as it was is no change
    void addNetWrites(ChunkDecoration &decoration, size_t slot, std::vector<ChunkWrite> &log) {
        sortWrites(log);
        for (size_t first = 0; first < log.size();) {
            size_t last = first;
            while (last + 1 < log.size() && log[last + 1].mIndex == log[first].mIndex)
                last++;
            if (log[first].mBefore != log[last].mAfter)
                decoration.add(slot, {log[first].mIndex, log[first].mBefore, log[last].mAfter});
            first = last + 1;
        }
    }

    void unpack(uint32_t index, int &x, int32_t &y, int &z, int &layer) {
        x = (int) (index & 15);
        z = (int) ((index >> 4) & 15);
        y = (int32_t) ((index >> 8) & 511) + LevelChunk::MIN_Y;
        layer = (int) (index >> 17);
    }

    std::tuple<int32_t, int32_t, int32_t> positionOf(const Tag &blockActor) {
        return std::make_tuple(blockActor.getInt("x"), blockActor.getInt("y"), blockActor.getInt("z"));
    }
}

void ChunkDecoration::add(size_t slot, const ChunkWrite &write) {
    const auto number = [this](const BlockState *state) {
        const auto found = std::find(mStates.begin(), mStates.end(), state);
        if (found != mStates.end())
            return (uint16_t) (found - mStates.begin());
        mStates.push_back(state);
        return (uint16_t) (mStates.size() - 1);
    };
    mWrites[slot].push_back({write.mIndex, number(write.mBefore), number(write.mAfter)});
}

size_t ChunkDecoration::bytes() const {
    size_t total = sizeof(ChunkDecoration) + mStates.size() * sizeof(const BlockState *) + mPendingTicks.size();
    for (const std::vector<Write> &writes: mWrites)
        total += writes.size() * sizeof(Write);
    // tags are small trees: a rough share each
    return total + (mBlockActors.size() + mEntities.size()) * 512;
}

TerrainCache::TerrainCache(const ChunkGenerator &generator, Decoration decoration)
        : mGenerator(generator), mDecoration(std::move(decoration)) {}

int32_t TerrainCache::decorationClass(int32_t chunkX, int32_t chunkZ) {
    static const int32_t CLASSES[2][2] = {{0, 1}, {3, 2}};
    return CLASSES[chunkZ & 1][chunkX & 1];
}

TerrainCache::GenerationClaim::~GenerationClaim() {
    {
        std::lock_guard<std::mutex> lock(mCache.mMutex);
        mCache.mGenerating.erase(mKey);
    }
    mCache.mPublished.notify_all();
}

int64_t TerrainCache::_packChunk(int32_t chunkX, int32_t chunkZ) {
    return ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
}

LevelChunk TerrainCache::terrain(int32_t chunkX, int32_t chunkZ) {
    return *_get(chunkX, chunkZ);
}

std::shared_ptr<const LevelChunk> TerrainCache::sharedTerrain(int32_t chunkX, int32_t chunkZ) {
    return _get(chunkX, chunkZ);
}

std::shared_ptr<const LevelChunk> TerrainCache::_get(int32_t chunkX, int32_t chunkZ, bool wait) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    WorldGenMetrics::addCacheLookup();
    {
        std::unique_lock<std::mutex> lock(mMutex);
        while (true) {
            const auto found = mChunks.find(key);
            if (found != mChunks.end()) {
                WorldGenMetrics::addCacheHit();
                if (wait)
                    mOrder.splice(mOrder.end(), mOrder, found->second.mOrder);
                return found->second.mTerrain;
            }
            if (mGenerating.count(key) == 0)
                break;

            if (!wait)
                return nullptr;
            mPublished.wait(lock);
        }
        mGenerating.insert(key);
    }

    const GenerationClaim claim{*this, key};
    LevelChunk chunk(chunkX, chunkZ);
    chunk.setDimension(mGenerator.getDimensionType());
    mGenerator.generate(chunk);
    mTerrainGenerations++;
    std::shared_ptr<const LevelChunk> shared = std::make_shared<const LevelChunk>(std::move(chunk));

    std::lock_guard<std::mutex> lock(mMutex);
    mOrder.push_back(key);
    Entry &entry = mChunks[key];
    entry.mTerrain = shared;
    entry.mOrder = std::prev(mOrder.end());
    while (mOrder.size() > MAX_CACHED_CHUNKS) {
        mChunks.erase(mOrder.front());
        mOrder.pop_front();
    }
    return shared;
}

void TerrainCache::prepareTerrain(int32_t chunkX, int32_t chunkZ) {
    _get(chunkX, chunkZ, false);
}

bool TerrainCache::hasTerrain(int32_t chunkX, int32_t chunkZ) {
    std::lock_guard<std::mutex> lock(mMutex);
    const int64_t key = _packChunk(chunkX, chunkZ);
    return mChunks.count(key) != 0 || mGenerating.count(key) != 0;
}

void TerrainCache::clear() {
    std::lock_guard<std::mutex> lock(mMutex);
    mChunks.clear();
    mOrder.clear();
    mStructures.clear();
    mDecorations.clear();
}

std::shared_ptr<const ChunkDecoration> TerrainCache::DecorationStore::find(int64_t key) {
    const auto found = mEntries.find(key);
    if (found == mEntries.end())
        return nullptr;

    mOrder.splice(mOrder.end(), mOrder, found->second.mOrder);
    return found->second.mDecoration;
}

bool TerrainCache::DecorationStore::store(int64_t key, std::shared_ptr<const ChunkDecoration> decoration,
                                          size_t maxBytes) {
    if (mEntries.find(key) != mEntries.end())
        return false;

    mBytes += decoration->bytes();
    mOrder.push_back(key);
    DecorationEntry &entry = mEntries[key];
    entry.mDecoration = std::move(decoration);
    entry.mOrder = std::prev(mOrder.end());
    // evicted ones are built again when asked for: same result, more time
    while (mBytes > maxBytes && mOrder.size() > 1) {
        const auto oldest = mEntries.find(mOrder.front());
        mBytes -= oldest->second.mDecoration->bytes();
        mEntries.erase(oldest);
        mOrder.pop_front();
    }
    return true;
}

void TerrainCache::DecorationStore::clear() {
    mEntries.clear();
    mOrder.clear();
    mBytes = 0;
}

bool TerrainCache::claimStructures(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> &found) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    std::unique_lock<std::mutex> lock(mMutex);
    while (true) {
        found = mStructures.find(key);
        if (found != nullptr)
            return false;
        if (mPlacingStructures.insert(key).second)
            return true;

        mStructuresPlaced.wait(lock);
    }
}

void TerrainCache::storeStructures(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> structures) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mPlacingStructures.erase(key);
        if (structures != nullptr)
            mStructures.store(key, std::move(structures), MAX_STRUCTURE_BYTES);
    }
    mStructuresPlaced.notify_all();
}

std::shared_ptr<const ChunkDecoration> TerrainCache::findDecoration(int32_t chunkX, int32_t chunkZ) {
    std::lock_guard<std::mutex> lock(mMutex);
    return mDecorations.find(_packChunk(chunkX, chunkZ));
}

bool TerrainCache::claimDecoration(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> &found,
                                   bool wait) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    std::unique_lock<std::mutex> lock(mMutex);
    while (true) {
        found = mDecorations.find(key);
        if (found != nullptr)
            return false;
        if (mDecorating.insert(key).second)
            return true;
        if (!wait) {
            found = nullptr;
            return false;
        }

        mDecorated.wait(lock);
    }
}

void TerrainCache::storeDecoration(int32_t chunkX, int32_t chunkZ, std::shared_ptr<const ChunkDecoration> decoration) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mDecorating.erase(key);
        if (decoration != nullptr && mDecorations.store(key, std::move(decoration), MAX_DECORATION_BYTES))
            mDecorationCount++;
    }
    mDecorated.notify_all();
}

void TerrainCache::awaitDecoration(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mMutex);
    mDecorated.wait_for(lock, timeout);
}

bool TerrainCache::findStartValue(const std::string &structure, int32_t startX, int32_t startZ, int32_t &value) {
    std::lock_guard<std::mutex> lock(mStartMutex);
    const auto found = mStartValues.find(std::make_tuple(structure, startX, startZ));
    if (found == mStartValues.end())
        return false;

    value = found->second;
    return true;
}

int32_t TerrainCache::storeStartValue(const std::string &structure, int32_t startX, int32_t startZ, int32_t value) {
    std::lock_guard<std::mutex> lock(mStartMutex);
    return mStartValues.emplace(std::make_tuple(structure, startX, startZ), value).first->second;
}

GeneratorChunkSource::GeneratorChunkSource(int64_t seed, DimensionType dimension, TerrainCache &cache)
        : mScratch("generator", 1, seed, dimension), mCache(cache) {
    mScratch.setTerrainCache(&cache);
    mSpareChunks.reserve(9);
}

void GeneratorChunkSource::apply(LevelChunk &chunk, const ChunkDecoration &decoration, size_t slot) {
    for (const ChunkDecoration::Write &write: decoration.mWrites[slot]) {
        int x = 0, z = 0, layer = 0;
        int32_t y = 0;
        unpack(write.mIndex, x, y, z, layer);
        if (&chunk.getBlock(x, y, z, layer) == decoration.mStates[write.mBefore])
            chunk.setBlock(x, y, z, layer, *decoration.mStates[write.mAfter]);
    }
}

std::vector<GeneratorChunkSource::Earlier> GeneratorChunkSource::_earlier(int32_t chunkX, int32_t chunkZ) {
    // the earlier classes around it; one two chunks away also writes into the chunk between, but only a feature
    // reaching 16 blocks out of each would meet it there, and reading it would cost a fresh chunk 3 times the work
    const int32_t own = TerrainCache::decorationClass(chunkX, chunkZ);
    std::vector<Earlier> earlier;
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++) {
            if (TerrainCache::decorationClass(chunkX + offsetX, chunkZ + offsetZ) < own)
                earlier.push_back({chunkX + offsetX, chunkZ + offsetZ, nullptr});
        }
    }
    return earlier;
}

void GeneratorChunkSource::_resolve(std::vector<Earlier> &chunks) {
    for (Earlier &chunk: chunks)
        chunk.mDecoration = _decoration(chunk.mX, chunk.mZ, false);
    for (Earlier &chunk: chunks) {
        if (chunk.mDecoration == nullptr)
            chunk.mDecoration = _decoration(chunk.mX, chunk.mZ, true);
    }
    std::sort(chunks.begin(), chunks.end(),
              [](const Earlier &a, const Earlier &b) { return appliesBefore(a.mX, a.mZ, b.mX, b.mZ); });
}

std::vector<GeneratorChunkSource::Earlier> GeneratorChunkSource::_around(int32_t chunkX, int32_t chunkZ) {
    std::vector<Earlier> around;
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++)
            around.push_back({chunkX + offsetX, chunkZ + offsetZ, nullptr});
    }
    _resolve(around);
    return around;
}

// a claim is held while the earlier classes decorate: waits only ever go to an earlier class, never in a circle
std::shared_ptr<const ChunkDecoration> GeneratorChunkSource::_decoration(int32_t chunkX, int32_t chunkZ, bool wait) {
    std::shared_ptr<const ChunkDecoration> found = mCache.findDecoration(chunkX, chunkZ);
    if (found != nullptr || !mCache.claimDecoration(chunkX, chunkZ, found, wait))
        return found;

    std::shared_ptr<const ChunkDecoration> decorated;
    try {
        // decorated first: the scratch level holds one at a time
        std::vector<Earlier> earlier = _earlier(chunkX, chunkZ);
        _resolve(earlier);
        decorated = _decorate(chunkX, chunkZ, earlier);
    } catch (...) {
        mCache.storeDecoration(chunkX, chunkZ, nullptr);
        throw;
    }
    mCache.storeDecoration(chunkX, chunkZ, decorated);
    return decorated;
}

// the scratch level empty again, even when a structure or a feature throws
struct GeneratorChunkSource::Staged {
    Level &mScratch;
    int32_t mChunkX;
    int32_t mChunkZ;
    std::array<std::vector<ChunkWrite>, 9> mLogs;
    std::array<LevelChunk *, 9> mChunks{};

    LevelChunk &centre() {
        return *mChunks[(size_t) slotOf(0, 0)];
    }

    ~Staged() {
        mScratch.setStructureCentre(nullptr);
        for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
            for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++) {
                mScratch.getBlockActors().unloadChunk(mChunkX + offsetX, mChunkZ + offsetZ);
                mScratch.dropChunk(mChunkX + offsetX, mChunkZ + offsetZ);
            }
        }
        mScratch.takeGeneratedEntities();
    }
};

std::unique_ptr<GeneratorChunkSource::Staged>
GeneratorChunkSource::_stage(int32_t chunkX, int32_t chunkZ,
                             const std::function<LevelChunk(int32_t, int32_t)> &chunkAt) {
    std::unique_ptr<Staged> staged(new Staged{mScratch, chunkX, chunkZ, {}, {}});
    // neighbours first, the centre last
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++) {
            if (offsetX != 0 || offsetZ != 0)
                staged->mChunks[(size_t) slotOf(offsetX, offsetZ)] =
                        &mScratch.insertChunk(chunkAt(chunkX + offsetX, chunkZ + offsetZ));
        }
    }
    staged->mChunks[(size_t) slotOf(0, 0)] = &mScratch.insertChunk(chunkAt(chunkX, chunkZ));
    for (size_t slot = 0; slot < 9; slot++)
        staged->mChunks[slot]->setWriteLog(&staged->mLogs[slot]);
    return staged;
}

std::shared_ptr<ChunkDecoration> GeneratorChunkSource::_collect(Staged &staged, bool centreOnly) {
    std::shared_ptr<ChunkDecoration> decorated = std::make_shared<ChunkDecoration>();
    BlockActorStore &generatedActors = mScratch.getBlockActors();
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++) {
            const size_t slot = (size_t) slotOf(offsetX, offsetZ);
            if (staged.mChunks[slot] != nullptr)
                staged.mChunks[slot]->setWriteLog(nullptr);
            if (centreOnly && (offsetX != 0 || offsetZ != 0))
                continue;
            addNetWrites(*decorated, slot, staged.mLogs[slot]);
            std::vector<Tag> actors = generatedActors.saveChunk(staged.mChunkX + offsetX, staged.mChunkZ + offsetZ);
            decorated->mBlockActors.insert(decorated->mBlockActors.end(), std::make_move_iterator(actors.begin()),
                                           std::make_move_iterator(actors.end()));
        }
    }
    std::sort(decorated->mBlockActors.begin(), decorated->mBlockActors.end(),
              [](const Tag &a, const Tag &b) { return positionOf(a) < positionOf(b); });
    decorated->mEntities = mScratch.takeGeneratedEntities();
    return decorated;
}

std::shared_ptr<const ChunkDecoration> GeneratorChunkSource::structures(int32_t chunkX, int32_t chunkZ) {
    std::shared_ptr<const ChunkDecoration> found;
    if (!mCache.claimStructures(chunkX, chunkZ, found))
        return found;

    std::shared_ptr<const ChunkDecoration> placed;
    try {
        placed = _placeStructures(chunkX, chunkZ);
    } catch (...) {
        mCache.storeStructures(chunkX, chunkZ, nullptr);
        throw;
    }
    mCache.storeStructures(chunkX, chunkZ, placed);
    return placed;
}

std::shared_ptr<const ChunkDecoration> GeneratorChunkSource::_placeStructures(int32_t chunkX, int32_t chunkZ) {
    // the pieces are clipped to the chunk: what they write into a neighbour is that neighbour's to place
    std::unique_ptr<Staged> staged;
    if (mCache.getGenerator().canDeferStructureNeighbours()) {
        staged.reset(new Staged{mScratch, chunkX, chunkZ, {}, {}});
        const size_t slot = (size_t) slotOf(0, 0);
        staged->mChunks[slot] = &mScratch.insertChunk(mCache.terrain(chunkX, chunkZ));
        staged->centre().setWriteLog(&staged->mLogs[slot]);
        mScratch.setStructureCentre(&staged->centre());
    } else {
        staged = _stage(chunkX, chunkZ, [this](int32_t x, int32_t z) {
            return mCache.terrain(x, z);
        });
    }
    LevelChunk &centre = staged->centre();
    mCache.getGenerator().placeStructures(mScratch, centre, nullptr);

    const std::shared_ptr<ChunkDecoration> placed = _collect(*staged, true);
    placed->mStructures = centre.getStructureBounds();
    placed->mPendingTicks = centre.getPendingTicks();
    return placed;
}

// copy assignment reuses the section palettes and packed words of the previous decoration
LevelChunk GeneratorChunkSource::_copyTerrain(int32_t x, int32_t z) {
    if (mSpareChunks.empty())
        return mCache.terrain(x, z);

    mSpareChunks.back() = *mCache.sharedTerrain(x, z);
    LevelChunk chunk = std::move(mSpareChunks.back());
    mSpareChunks.pop_back();
    return chunk;
}

std::shared_ptr<const ChunkDecoration> GeneratorChunkSource::_decorate(int32_t chunkX, int32_t chunkZ,
                                                                       const std::vector<Earlier> &earlier) {
    // placed before the scratch level holds the 3x3: placing stages its own
    std::array<std::shared_ptr<const ChunkDecoration>, 9> placed;
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++)
            placed[(size_t) slotOf(offsetX, offsetZ)] = structures(chunkX + offsetX, chunkZ + offsetZ);
    }

    const std::unique_ptr<Staged> staged = _stage(chunkX, chunkZ, [&](int32_t x, int32_t z) {
        LevelChunk chunk = _copyTerrain(x, z);
        apply(chunk, *placed[(size_t) slotOf(x - chunkX, z - chunkZ)], (size_t) slotOf(0, 0));
        for (const Earlier &other: earlier) {
            if (std::abs(other.mX - x) <= 1 && std::abs(other.mZ - z) <= 1)
                apply(chunk, *other.mDecoration, (size_t) slotOf(x - other.mX, z - other.mZ));
        }
        return chunk;
    });
    LevelChunk &centre = staged->centre();
    if (mCache.getDecoration())
        mCache.getDecoration()(mScratch, centre);
    else
        mCache.getGenerator().decorate(mScratch, centre, nullptr);

    const std::shared_ptr<ChunkDecoration> result = _collect(*staged, false);
    // a spring can land in a neighbour: the record holds the ticks of the whole 3x3
    for (const LevelChunk *chunk: staged->mChunks)
        result->mPendingTicks = TickRecord::merge(result->mPendingTicks, chunk->getPendingTicks());
    for (LevelChunk *chunk: staged->mChunks)
        mSpareChunks.push_back(std::move(*chunk));
    return result;
}

LevelChunk GeneratorChunkSource::generate(int32_t chunkX, int32_t chunkZ, std::vector<Tag> &blockActors,
                                          std::vector<Tag> &entities, uint16_t skipped) {
    // held until the chunk is finished: its decorations read many other chunks' terrain meanwhile
    const std::shared_ptr<const LevelChunk> terrain = mCache.sharedTerrain(chunkX, chunkZ);
    LevelChunk chunk = *terrain;
    _finish(chunk, blockActors, entities, skipped);
    return chunk;
}

void GeneratorChunkSource::populate(LevelChunk &chunk, std::vector<Tag> &blockActors, std::vector<Tag> &entities,
                                    uint16_t skipped) {
    _finish(chunk, blockActors, entities, skipped);
}

std::vector<GeneratorChunkSource::Need> GeneratorChunkSource::missing(int32_t chunkX, int32_t chunkZ) {
    std::vector<Need> decorations;
    std::unordered_set<int64_t> seen;
    const auto pack = [](int32_t x, int32_t z) { return ((int64_t) x << 32) | (uint32_t) z; };
    std::vector<std::pair<int32_t, int32_t>> pending;
    for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
        for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++)
            pending.emplace_back(chunkX + offsetX, chunkZ + offsetZ);
    }
    // a cached decoration needs nothing more
    while (!pending.empty()) {
        const std::pair<int32_t, int32_t> at = pending.back();
        pending.pop_back();
        if (!seen.insert(pack(at.first, at.second)).second || mCache.findDecoration(at.first, at.second) != nullptr)
            continue;

        decorations.push_back({at.first, at.second, true});
        const int32_t own = TerrainCache::decorationClass(at.first, at.second);
        for (int32_t offsetX = -1; offsetX <= 1; offsetX++) {
            for (int32_t offsetZ = -1; offsetZ <= 1; offsetZ++) {
                if (TerrainCache::decorationClass(at.first + offsetX, at.second + offsetZ) < own)
                    pending.emplace_back(at.first + offsetX, at.second + offsetZ);
            }
        }
    }

    // defer the outer ring when only a structure crossing a boundary needs it
    const int32_t radius = mCache.getGenerator().canDeferStructureNeighbours() ? 1 : 2;
    std::vector<Need> needs;
    std::unordered_set<int64_t> terrains;
    for (const Need &decoration: decorations) {
        for (int32_t offsetX = -radius; offsetX <= radius; offsetX++) {
            for (int32_t offsetZ = -radius; offsetZ <= radius; offsetZ++) {
                const int32_t x = decoration.mX + offsetX;
                const int32_t z = decoration.mZ + offsetZ;
                if (terrains.insert(pack(x, z)).second && !mCache.hasTerrain(x, z))
                    needs.push_back({x, z, false});
            }
        }
    }
    std::stable_sort(decorations.begin(), decorations.end(), [](const Need &a, const Need &b) {
        return appliesBefore(a.mX, a.mZ, b.mX, b.mZ);
    });
    needs.insert(needs.end(), decorations.begin(), decorations.end());
    return needs;
}

bool GeneratorChunkSource::prepare(const Need &need) {
    if (!need.mDecoration) {
        mCache.prepareTerrain(need.mX, need.mZ);
        return true;
    }

    std::shared_ptr<const ChunkDecoration> found = mCache.findDecoration(need.mX, need.mZ);
    if (found != nullptr || !mCache.claimDecoration(need.mX, need.mZ, found, false))
        return true;

    // no wait on another worker's decoration: this one is released and taken again once they are done
    std::shared_ptr<const ChunkDecoration> decorated;
    try {
        std::vector<Earlier> earlier = _earlier(need.mX, need.mZ);
        bool ready = true;
        for (Earlier &chunk: earlier) {
            chunk.mDecoration = _decoration(chunk.mX, chunk.mZ, false);
            ready = ready && chunk.mDecoration != nullptr;
        }
        if (ready) {
            std::sort(earlier.begin(), earlier.end(),
                      [](const Earlier &a, const Earlier &b) { return appliesBefore(a.mX, a.mZ, b.mX, b.mZ); });
            decorated = _decorate(need.mX, need.mZ, earlier);
        }
    } catch (...) {
        mCache.storeDecoration(need.mX, need.mZ, nullptr);
        throw;
    }
    mCache.storeDecoration(need.mX, need.mZ, decorated);
    return decorated != nullptr;
}

void GeneratorChunkSource::_finish(LevelChunk &chunk, std::vector<Tag> &blockActors, std::vector<Tag> &entities,
                                   uint16_t skipped) {
    const int32_t chunkX = chunk.getX();
    const int32_t chunkZ = chunk.getZ();
    std::vector<Earlier> around = _around(chunkX, chunkZ);
    around.erase(std::remove_if(around.begin(), around.end(),
                                [&](const Earlier &other) {
                                    return (skipped >> slotOf(other.mX - chunkX, other.mZ - chunkZ) & 1) != 0;
                                }),
                 around.end());
    // its structures under every decoration, left out with its own
    const bool own = (skipped >> slotOf(0, 0) & 1) == 0;
    if (own)
        around.insert(around.begin(), {chunkX, chunkZ, structures(chunkX, chunkZ)});

    // a block actor stays while its block is its decoration's: its own write placed, no later one over it; one
    // per decoration, two may place one at a position
    struct Actor {
        size_t mIndex;
        const Tag *mTag;
        bool mKept;
    };
    std::map<std::tuple<int32_t, int32_t, int32_t>, std::vector<Actor>> actors;
    for (size_t index = 0; index < around.size(); index++) {
        for (const Tag &actor: around[index].mDecoration->mBlockActors) {
            const auto position = positionOf(actor);
            if ((std::get<0>(position) >> 4) == chunkX && (std::get<2>(position) >> 4) == chunkZ)
                actors[position].push_back({index, &actor, true});
        }
    }

    for (size_t index = 0; index < around.size(); index++) {
        const Earlier &other = around[index];
        const size_t slot = (size_t) slotOf(chunkX - other.mX, chunkZ - other.mZ);
        if (actors.empty()) {
            apply(chunk, *other.mDecoration, slot);
            continue;
        }
        for (size_t write = 0; write < other.mDecoration->mWrites[slot].size(); write++) {
            const ChunkWrite placing = other.mDecoration->get(slot, write);
            int x = 0, z = 0, layer = 0;
            int32_t y = 0;
            unpack(placing.mIndex, x, y, z, layer);
            const bool placed = &chunk.getBlock(x, y, z, layer) == placing.mBefore;
            if (placed)
                chunk.setBlock(x, y, z, layer, *placing.mAfter);
            if (layer != 0)
                continue;
            const auto found = actors.find(std::make_tuple(chunkX * 16 + x, y, chunkZ * 16 + z));
            if (found == actors.end())
                continue;
            for (Actor &actor: found->second) {
                if (placed ? index > actor.mIndex : index == actor.mIndex)
                    actor.mKept = false;
            }
        }
    }

    // the latest kept one: two kept at one position both placed nothing there, the later decoration ran last
    for (const auto &position: actors) {
        const Actor *kept = nullptr;
        for (const Actor &actor: position.second) {
            if (actor.mKept && (kept == nullptr || actor.mIndex > kept->mIndex))
                kept = &actor;
        }
        if (kept != nullptr)
            blockActors.push_back(*kept->mTag);
    }

    // the structures first, then the decoration: what each placed in the chunk itself
    entities.clear();
    for (const Earlier &other: around) {
        chunk.setPendingTicks(TickRecord::merge(
                chunk.getPendingTicks(), TickRecord::ofChunk(other.mDecoration->mPendingTicks, chunkX, chunkZ)));
        if (other.mX != chunkX || other.mZ != chunkZ)
            continue;
        entities.insert(entities.end(), other.mDecoration->mEntities.begin(), other.mDecoration->mEntities.end());
        if (&other == &around.front())
            chunk.getStructureBounds() = other.mDecoration->mStructures;
    }
    if (!chunk.hasHeightmap())
        LightSystem::computeHeightmap(chunk);
    chunk.setPopulated(true);
}

#include "World/Level/LevelGen/Feature/BlockManager.h"

#include "World/Actor/Mob/Neutral/BeeActor.h"
#include "World/Level/Block/Actor/BeehiveBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/SubChunk.h"

namespace {
    const BlockState &airState() {
        static const BlockState state = VanillaBlocks::AIR().toBlockState();
        return state;
    }
}

BlockManager::BlockManager(Level &level) : mLevel(&level) {}

BlockManager::BlockManager(Level &level, std::pmr::memory_resource &storage, RuleReads &reads, int32_t x, int32_t z)
        : mReads(&reads), mLevel(&level), mPlaces(&storage) {
    reads.mX = x;
    reads.mZ = z;
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz)
            reads.mChunks[(size_t) ((dx + 1) * 3 + dz + 1)] = level.peekChunkPtr(x + dx, z + dz);
    }
}

void BlockManager::_markWritten(int64_t key) {
    if (mReads == nullptr)
        return;

    // hashXYZ offsets x and z by a multiple of 32 and y by 400, with a minimum height of -64
    const uint32_t y = (uint32_t) ((key >> 1) & 1023) - 336u;
    const uint32_t index = (y << 10) | (uint32_t) (((key >> 37) & 31) << 5) | (uint32_t) ((key >> 11) & 31);
    if ((index >> 6) < mReads->mWritten.size())
        mReads->mWritten[index >> 6] |= uint64_t{1} << (index & 63);
}

int64_t BlockManager::hashXYZ(int32_t x, int32_t y, int32_t z) {
    return (((int64_t) (x + 30000000) & 0x3FFFFFFLL) << 37) | (((int64_t) (z + 30000000) & 0x3FFFFFFLL) << 11)
           | (((int64_t) (y + 400) & 0x3FFLL) << 1);
}

const BlockState &BlockManager::getBlockAt(int32_t x, int32_t y, int32_t z) {
    return _getBlockAt(x, y, z, 0);
}

const BlockState &BlockManager::getExtraBlockAt(int32_t x, int32_t y, int32_t z) {
    return _getBlockAt(x, y, z, 1);
}

const BlockState &BlockManager::_getBlockAt(int32_t x, int32_t y, int32_t z, int32_t layer) {
    const int64_t key = hashXYZ(x, y, z) | layer;

    const uint32_t index = ((((uint32_t) y + 64u) & 1023u) << 10) | ((x & 31) << 5) | (z & 31);
    if (mReads == nullptr || ((index >> 6) < mReads->mWritten.size()
                              && (mReads->mWritten[index >> 6] & (uint64_t{1} << (index & 63))) != 0)) {
        const auto cached = mPlaces.find(key);
        if (cached != mPlaces.end())
            return *cached->second;
    }

    for (const BlockManager *pending = mPending; pending != nullptr; pending = pending->mPending) {
        const auto found = pending->mPlaces.find(key);
        if (found != pending->mPlaces.end())
            return *found->second;
    }

    if (mReads != nullptr && y >= LevelChunk::MIN_Y && y <= LevelChunk::MAX_Y) {
        const int32_t dx = (x >> 4) - mReads->mX;
        const int32_t dz = (z >> 4) - mReads->mZ;
        if (dx >= -1 && dx <= 1 && dz >= -1 && dz <= 1) {
            const LevelChunk *chunk = mReads->mChunks[(size_t) ((dx + 1) * 3 + dz + 1)];
            if (chunk != nullptr)
                return chunk->getBlock(x & 15, y, z & 15, layer);
        }
    }

    const BlockState *state = mLevel->peekBlockPtr(x, y, z, layer);
    return state == nullptr ? airState() : *state;
}

const BlockState *BlockManager::getCachedBlock(int32_t x, int32_t y, int32_t z, int32_t layer) const {
    const auto cached = mPlaces.find(hashXYZ(x, y, z) | layer);
    if (cached == mPlaces.end())
        return nullptr;

    return cached->second;
}

void BlockManager::setBlockStateAt(int32_t x, int32_t y, int32_t z, const BlockState &state) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return;

    const int64_t key = hashXYZ(x, y, z);
    const BlockState *interned = SubChunk::intern(state);
    _markWritten(key);
    mPlaces[key] = interned;
}

void BlockManager::populateBeeNest(int32_t x, int32_t y, int32_t z, int32_t beeCount) {
    constexpr int32_t GENERATED_STAY_TICKS = 600;
    BeehiveBlockActor &hive = getLevel().getBlockActors().getOrCreate<BeehiveBlockActor>(Vector3i(x, y, z));
    for (int32_t bee = 0; bee < beeCount; bee++) {
        Tag saveData = Tag::ofCompound();
        saveData.putString("identifier", BeeActor::IDENTIFIER);
        hive.addOccupant(BeeActor::IDENTIFIER, std::move(saveData), GENERATED_STAY_TICKS);
    }
}

void BlockManager::storeGeneratedBlockActor(Tag data) {
    mLevel->getBlockActors().keepGenerated(data);
}

void BlockManager::setExtraBlockAt(int32_t x, int32_t y, int32_t z, const BlockState &state) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return;

    const int64_t key = hashXYZ(x, y, z) | 1;
    const BlockState *interned = SubChunk::intern(state);
    _markWritten(key);
    mPlaces[key] = interned;
}

bool BlockManager::isCached(int32_t x, int32_t y, int32_t z) const {
    return mPlaces.find(hashXYZ(x, y, z)) != mPlaces.end();
}

void BlockManager::merge(const BlockManager &other) {
    for (const auto &entry: other.mPlaces) {
        _markWritten(entry.first);
        mPlaces[entry.first] = entry.second;
    }
}

void BlockManager::setOverflowSink(int32_t centerChunkX, int32_t centerChunkZ,
                                   std::vector<GeneratedBlockChange> *sink) {
    mCenterChunkX = centerChunkX;
    mCenterChunkZ = centerChunkZ;
    mOverflowSink = sink;
}

void BlockManager::applySubChunkUpdate() {
    for (const std::pair<const int64_t, const BlockState *> &entry: mPlaces) {
        const int64_t key = entry.first;
        const int32_t x = (int32_t) ((key >> 37) & 0x3FFFFFFLL) - 30000000;
        const int32_t z = (int32_t) ((key >> 11) & 0x3FFFFFFLL) - 30000000;
        const int32_t y = (int32_t) ((key >> 1) & 0x3FFLL) - 400;
        const int32_t layer = (int32_t) (key & 1);

        if (mOverflowSink != nullptr && ((x >> 4) != mCenterChunkX || (z >> 4) != mCenterChunkZ)) {
            GeneratedBlockChange change;
            change.mX = x;
            change.mY = y;
            change.mZ = z;
            change.mLayer = layer;
            change.mState = entry.second;
            mOverflowSink->push_back(change);
        }

        // a staged neighbour takes it too: the next decorations read it
        LevelChunk *chunk = mLevel->peekChunkPtr(x >> 4, z >> 4);
        if (chunk == nullptr)
            continue;

        chunk->setBlock(x & 15, y, z & 15, layer, *entry.second);
    }

    mPlaces.clear();
}

int32_t BlockManager::getHeightAt(int32_t x, int32_t z) {
    LevelChunk *chunk = mLevel->peekChunkPtr(x >> 4, z >> 4);
    if (chunk == nullptr)
        return LevelChunk::MIN_Y;

    return chunk->getHeight(x & 15, z & 15);
}

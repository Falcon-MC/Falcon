#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/LiquidView.h"

static_assert(LightStorage::SECTION_COUNT == LevelChunk::SUB_CHUNK_COUNT && LightStorage::MIN_Y == LevelChunk::MIN_Y,
              "LightStorage sections must match the chunk sub-chunks");

#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <stdexcept>

namespace {
    bool holdsSkyLight(const BlockState &state) {
        return BlockLightProperties::holdsSkyLight(BlockLightProperties::packed(state));
    }
}

uint64_t LevelChunkInstance::next() {
    static std::atomic<uint64_t> counter(0);
    return counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

LevelChunk::LevelChunk(int32_t x, int32_t z) : mX(x), mZ(z), mBiomeId(1), mDirty(false) {
    mSubChunks.reserve(SUB_CHUNK_COUNT);
    for (int i = 0; i < SUB_CHUNK_COUNT; i++)
        mSubChunks.push_back(SubChunk((int8_t) (LOWEST_SUB_CHUNK_Y + i)));
}

void LevelChunk::invalidateNetworkCaches() {
    // swap releases what clear() keeps; runs on save copies, where encoded buffers are dead weight
    std::vector<std::string>().swap(mSubChunkNetworkCache);
    std::vector<uint8_t>().swap(mSubChunkNetworkValid);
    std::unordered_map<const BlockNetworkIdMap *, std::vector<std::string>>().swap(mTranslatedSubChunkCache);
    mSkyHeightsCache = LevelChunkSkyHeights();
    std::string().swap(mNetworkAnchorCache);
    mSkyHeightsValid = false;
    mNetworkAnchorValid = false;
}

void LevelChunk::pack() {
    if (mPacked)
        return;

    std::string raw;
    for (const SubChunk &subChunk: mSubChunks)
        subChunk.packRaw(raw);
    mSkyLight.packRaw(raw);
    mBlockLight.packRaw(raw);

    // index words are long runs of a few values: even the fastest zlib level shrinks them several fold
    uLongf size = compressBound((uLong) raw.size());
    std::string packed(sizeof(uint32_t) + size, '\0');
    const uint32_t rawSize = (uint32_t) raw.size();
    std::memcpy(&packed[0], &rawSize, sizeof(rawSize));
    if (compress2((Bytef *) &packed[sizeof(uint32_t)], &size, (const Bytef *) raw.data(), (uLong) raw.size(),
                  Z_BEST_SPEED)
        != Z_OK)
        return;

    packed.resize(sizeof(uint32_t) + size);
    packed.shrink_to_fit();
    mPackedData = std::move(packed);
    std::vector<SubChunk>().swap(mSubChunks);
    mSkyLight.clear();
    mBlockLight.clear();
    invalidateNetworkCaches();
    mPacked = true;
}

void LevelChunk::_unpack() const {
    uint32_t rawSize = 0;
    std::memcpy(&rawSize, mPackedData.data(), sizeof(rawSize));
    std::string raw(rawSize, '\0');
    uLongf size = rawSize;
    if (uncompress((Bytef *) &raw[0], &size, (const Bytef *) mPackedData.data() + sizeof(uint32_t),
                   (uLong) (mPackedData.size() - sizeof(uint32_t)))
                != Z_OK
        || size != rawSize)
        throw std::logic_error("Packed chunk could not be unpacked");

    RawPack::Reader reader(raw.data(), raw.size());
    std::vector<SubChunk> subChunks;
    subChunks.reserve(SUB_CHUNK_COUNT);
    for (int i = 0; i < SUB_CHUNK_COUNT; i++) {
        subChunks.push_back(SubChunk((int8_t) (LOWEST_SUB_CHUNK_Y + i)));
        if (!subChunks.back().unpackRaw(reader))
            throw std::logic_error("Packed chunk holds a malformed section");
    }
    if (!mSkyLight.unpackRaw(reader) || !mBlockLight.unpackRaw(reader) || !reader.atEnd())
        throw std::logic_error("Packed chunk holds malformed light");

    mSubChunks = std::move(subChunks);
    mRandomTickDirtySections = (uint32_t{1} << SUB_CHUNK_COUNT) - 1;
    std::string().swap(mPackedData);
    mPacked = false;
}

bool LevelChunk::consumeAccessed() {
    const bool accessed = mAccessed;
    mAccessed = false;
    return accessed;
}

int32_t LevelChunk::getHeight(int x, int z) const {
    if (mHeightmap.empty())
        return MIN_Y;

    const int16_t height = mHeightmap[(size_t) ((z << 4) | x)];
    return height == (int16_t) UNKNOWN_HEIGHT ? MIN_Y : height;
}

bool LevelChunk::hasHeight(int x, int z) const {
    if (mHeightmap.empty())
        return false;

    return mHeightmap[(size_t) ((z << 4) | x)] != (int16_t) UNKNOWN_HEIGHT;
}

void LevelChunk::setHeight(int x, int z, int32_t height) {
    if (mHeightmap.empty())
        mHeightmap.assign(256, (int16_t) UNKNOWN_HEIGHT);

    mHeightmap[(size_t) ((z << 4) | x)] = (int16_t) height;
}

int LevelChunk::getSkyLight(int x, int32_t y, int z) const {
    _ensureUnpacked();
    if (y < MIN_Y || y > MAX_Y)
        return 0;

    return mSkyLight.get(x, y, z);
}

void LevelChunk::setSkyLight(int x, int32_t y, int z, int value) {
    _ensureUnpacked();
    if (y < MIN_Y || y > MAX_Y)
        return;

    mSkyLight.set(x, y, z, value);
}

void LevelChunk::fillOpenSky(const std::array<int32_t, 256> &heights, uint8_t value) {
    _ensureUnpacked();
    mSkyLight.fillAbove(heights, value);
}

int LevelChunk::getBlockLight(int x, int32_t y, int z) const {
    _ensureUnpacked();
    if (y < MIN_Y || y > MAX_Y)
        return 0;

    return mBlockLight.get(x, y, z);
}

void LevelChunk::setBlockLight(int x, int32_t y, int z, int value) {
    _ensureUnpacked();
    if (y < MIN_Y || y > MAX_Y)
        return;

    mBlockLight.set(x, y, z, value);
}

void LevelChunk::clearSkyLight() {
    _ensureUnpacked();
    mSkyLight.clear();
    mHeightmap.clear();
}

void LevelChunk::compactLight() {
    _ensureUnpacked();
    mSkyLight.compact();
    mBlockLight.compact();
}

void LevelChunk::compactBiomes() {
    _ensureUnpacked();
    ++mNetworkRevision;
    for (SubChunk &subChunk: mSubChunks)
        subChunk.compactBiomes();
}

const BlockState &LevelChunk::getBlock(int x, int32_t y, int z) const {
    _ensureUnpacked();
    static const BlockState air;

    if (y < MIN_Y || y > MAX_Y)
        return air;

    return mSubChunks[subChunkIndexFor(y)].getBlock(x, y & 15, z);
}

const BlockState &LevelChunk::getBlock(int x, int32_t y, int z, int layer) const {
    _ensureUnpacked();
    static const BlockState air;

    if (y < MIN_Y || y > MAX_Y)
        return air;

    return mSubChunks[subChunkIndexFor(y)].getBlock(x, y & 15, z, layer);
}

void LevelChunk::setBlock(int x, int32_t y, int z, const BlockState &state) {
    _ensureUnpacked();
    ++mNetworkRevision;
    if (y < MIN_Y || y > MAX_Y)
        return;

    const int index = subChunkIndexFor(y);
    if (mWriteLog.mWrites != nullptr) {
        const BlockState &before = mSubChunks[index].getBlock(x, y & 15, z);
        mSubChunks[index].setBlock(x, y & 15, z, state);
        mWriteLog.mWrites->push_back({(uint32_t) (x | z << 4 | (y - MIN_Y) << 8), &before,
                                      &mSubChunks[index].getBlock(x, y & 15, z)});
    } else {
        mSubChunks[index].setBlock(x, y & 15, z, state);
    }
    _invalidatePrimaryBlockWrite(index);
}

void LevelChunk::setBlockColumn(int x, int32_t y, int z, const std::array<const BlockState *, 8> &states) {
    if (y < MIN_Y || y > MAX_Y || (y & 7) != 0 || mWriteLog.mWrites != nullptr) {
        for (int i = 0; i < 8; ++i) {
            if (states[i] != nullptr && y <= MAX_Y - i)
                setBlock(x, y + i, z, *states[i]);
        }
        return;
    }

    const auto count = std::count_if(states.begin(), states.end(), [](const BlockState *state) {
        return state != nullptr;
    });
    if (count == 0)
        return;

    _ensureUnpacked();
    mNetworkRevision += (uint32_t) count;
    const int index = subChunkIndexFor(y);
    mSubChunks[index].setBlockColumn(x, y & 15, z, states);
    _invalidatePrimaryBlockWrite(index);
}

void LevelChunk::fillBlockLayer(int32_t y, const BlockState &state) {
    if (y < MIN_Y || y > MAX_Y)
        return;

    if (mWriteLog.mWrites != nullptr) {
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z)
                setBlock(x, y, z, state);
        }
        return;
    }

    _ensureUnpacked();
    ++mNetworkRevision;
    const int index = subChunkIndexFor(y);
    mSubChunks[index].fillBlockLayer(y & 15, state);
    _invalidatePrimaryBlockWrite(index);
}

void LevelChunk::_invalidatePrimaryBlockWrite(int index) {
    mRandomTickDirtySections |= uint32_t{1} << index;
    mNetworkSubChunkCount = -1;
    if (!mSubChunkNetworkValid.empty())
        mSubChunkNetworkValid[(size_t) index] = 0;
    for (auto &translated: mTranslatedSubChunkCache)
        translated.second[(size_t) index].clear();
    mSkyHeightsValid = false;
    mNetworkAnchorValid = false;
    mDirty = true;
}

void LevelChunk::setBlock(int x, int32_t y, int z, int layer, const BlockState &state) {
    _ensureUnpacked();
    ++mNetworkRevision;
    if (y < MIN_Y || y > MAX_Y)
        return;

    if (layer <= 0) {
        setBlock(x, y, z, state);
        return;
    }

    const int index = subChunkIndexFor(y);
    mRandomTickDirtySections |= uint32_t{1} << index;
    mNetworkSubChunkCount = -1;
    if (mWriteLog.mWrites != nullptr) {
        const BlockState &before = mSubChunks[index].getBlock(x, y & 15, z, layer);
        mSubChunks[index].setBlock(x, y & 15, z, layer, state);
        mWriteLog.mWrites->push_back({(uint32_t) (x | z << 4 | (y - MIN_Y) << 8 | 1 << 17), &before,
                                      &mSubChunks[index].getBlock(x, y & 15, z, layer)});
    } else {
        mSubChunks[index].setBlock(x, y & 15, z, layer, state);
    }
    mSkyHeightsValid = false;
    mNetworkAnchorValid = false;
    if (!mSubChunkNetworkValid.empty())
        mSubChunkNetworkValid[(size_t) index] = 0;
    for (auto &translated: mTranslatedSubChunkCache)
        translated.second[(size_t) index].clear();
    mDirty = true;
}

LevelChunk::RandomTickSections LevelChunk::getRandomTickSections(bool (*mayTick)(const BlockState &)) const {
    if (mRandomTickDirtySections == 0)
        return mRandomTickSections;

    _ensureUnpacked();
    while (mRandomTickDirtySections != 0) {
        const int index = std::countr_zero(mRandomTickDirtySections);
        const uint32_t bit = uint32_t{1} << index;
        const auto &section = mSubChunks[index];
        mRandomTickSections.mNonEmpty &= ~bit;
        mRandomTickSections.mEligible &= ~bit;
        if (!section.isEmpty()) {
            mRandomTickSections.mNonEmpty |= bit;
            if (section.hasRandomTickStates(mayTick))
                mRandomTickSections.mEligible |= bit;
        }
        mRandomTickDirtySections &= ~bit;
    }
    auto &sections = mRandomTickSections;
    const uint32_t first = sections.mEligible;
    const uint32_t second = first & (first - 1);
    const auto drawNumber = [&](uint32_t eligible) -> uint8_t {
        if (eligible == 0)
            return 0;
        const uint32_t bit = uint32_t{1} << std::countr_zero(eligible);
        return (uint8_t) (std::popcount(sections.mNonEmpty & (bit - 1)) + 1);
    };
    sections.mFirstEligibleYMask = first == 0 ? 0 : mSubChunks[std::countr_zero(first)].getRandomTickYMask();
    sections.mSecondEligibleYMask = second == 0 ? 0 : mSubChunks[std::countr_zero(second)].getRandomTickYMask();
    sections.mNonEmptyCount = (uint8_t) std::popcount(sections.mNonEmpty);
    sections.mFirstDraw = (second & (second - 1)) != 0 ? UINT8_MAX : drawNumber(first);
    sections.mSecondDraw = drawNumber(second);
    return sections;
}

void LevelChunk::forEachBlock(
        const std::function<void(int32_t, int32_t, int32_t, const BlockState &)> &callback) const {
    for (int32_t y = MIN_Y; y <= MAX_Y; ++y) {
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                callback(mX * 16 + x, y, mZ * 16 + z, getBlock(x, y, z));
        }
    }
}

void LevelChunk::setDimension(DimensionType dimension) {
    ++mNetworkRevision;
    mDimension = dimension;
    mFirstNetworkSubChunk = Dimension::getLowestSubChunkIndex(dimension);
    mNetworkSubChunkLimit = Dimension::getSubChunkCount(dimension);
    mNetworkSubChunkCount = -1;
    mNetworkAnchorValid = false;
}

int LevelChunk::getNetworkSubChunkCount() const {
    if (mNetworkSubChunkCount >= 0)
        return mNetworkSubChunkCount;

    _ensureUnpacked();
    const int last = mFirstNetworkSubChunk + mNetworkSubChunkLimit - 1;

    for (int i = last; i >= mFirstNetworkSubChunk; i--) {
        if (!mSubChunks[i].isEmpty())
            return mNetworkSubChunkCount = i - mFirstNetworkSubChunk + 1;
    }

    return mNetworkSubChunkCount = 0;
}

void LevelChunk::setBiome(uint32_t biomeId) {
    _ensureUnpacked();
    ++mNetworkRevision;
    mBiomeId = biomeId;
    mNetworkAnchorValid = false;

    for (SubChunk &subChunk: mSubChunks)
        subChunk.fillBiome(biomeId);
}

void LevelChunk::setBiomeAt(int x, int32_t y, int z, uint32_t biomeId) {
    _ensureUnpacked();
    ++mNetworkRevision;
    if (y < MIN_Y || y > MAX_Y)
        return;

    mSubChunks[subChunkIndexFor(y)].setBiome(x, y & 15, z, biomeId);
    mNetworkAnchorValid = false;
}

void LevelChunk::setGeneratedBiomes(int index, const std::array<uint32_t, SubChunk::BLOCK_COUNT> &biomes) {
    _ensureUnpacked();
    mNetworkRevision += SubChunk::BLOCK_COUNT;
    mSubChunks[index].setGeneratedBiomes(biomes);
    mNetworkAnchorValid = false;
}

void LevelChunk::fillSubChunkBiome(int index, uint32_t biomeId) {
    _ensureUnpacked();
    ++mNetworkRevision;
    mSubChunks[index].fillBiome(biomeId);
    mNetworkAnchorValid = false;
}

uint32_t LevelChunk::getBiomeAt(int x, int32_t y, int z) const {
    _ensureUnpacked();
    if (y < MIN_Y || y > MAX_Y)
        return mBiomeId;

    return mSubChunks[subChunkIndexFor(y)].getBiome(x, y & 15, z);
}

void LevelChunk::setColumnBiome(int x, int z, uint32_t biomeId) {
    for (int32_t y = MIN_Y; y <= MAX_Y; y++)
        setBiomeAt(x, y, z, biomeId);
}

uint32_t LevelChunk::getColumnBiome(int x, int z) const {
    return getBiomeAt(x, 63, z);
}

std::string LevelChunk::encodeBiomes(int sectionCount) const {
    _ensureUnpacked();
    BinaryStream stream;

    for (int i = 0; i < sectionCount; i++)
        mSubChunks[mFirstNetworkSubChunk + i].writeBiomes(stream, false);

    return stream.getBuffer();
}

bool LevelChunk::readBiomesPersistent(ReadOnlyBinaryStream &stream, int firstSection, int sectionCount) {
    _ensureUnpacked();
    ++mNetworkRevision;
    const int end = std::min(firstSection + sectionCount, SUB_CHUNK_COUNT);
    for (int i = firstSection; i < end; i++) {
        if (!mSubChunks[i].readBiomes(stream, i > firstSection ? &mSubChunks[i - 1] : nullptr))
            return false;
    }

    mBiomeId = getBiomeAt(0, 63, 0);
    mNetworkAnchorValid = false;
    return true;
}

std::string LevelChunk::encodeBiomesPersistent(int firstSection, int sectionCount) const {
    _ensureUnpacked();
    BinaryStream stream;

    // like the game, sections above the highest non-empty one repeat it instead of keeping their own biomes
    int storedCount = sectionCount;
    while (storedCount > 1 && mSubChunks[firstSection + storedCount - 1].isEmpty())
        storedCount--;

    for (int i = 0; i < sectionCount; i++) {
        if (i < storedCount)
            mSubChunks[firstSection + i].writeBiomes(stream, true);
        else
            stream.putByte(SubChunk::BIOME_COPY_PREVIOUS);
    }

    return stream.getBuffer();
}

std::string LevelChunk::encodeNetwork(const BlockNetworkIdMap *blockIds) const {
    BinaryStream stream;

    const int sectionCount = getNetworkSubChunkCount();

    // sub-chunks up to the highest non-empty one, one biome palette per sent section, then a 0 border block
    // count; block actors appended by the caller
    for (int i = 0; i < sectionCount; i++) {
        if (blockIds == nullptr)
            stream.put(encodeSubChunkNetwork(mFirstNetworkSubChunk + i));
        else
            stream.put(encodeSubChunkNetwork(mFirstNetworkSubChunk + i, *blockIds));
    }

    stream.put(encodeBiomes(sectionCount));
    stream.putByte(0);

    return stream.getBuffer();
}

LevelChunkNetworkSnapshot LevelChunk::snapshotNetwork() const {
    LevelChunkNetworkSnapshot snapshot;
    const int sectionCount = getNetworkSubChunkCount();
    snapshot.mSections.reserve((size_t) sectionCount);
    for (int i = 0; i < sectionCount; i++) {
        const SubChunk &section = mSubChunks[(size_t) (mFirstNetworkSubChunk + i)];
        section.cacheStateHashes();
        snapshot.mSections.push_back(section);
    }
    return snapshot;
}

size_t LevelChunk::snapshotNetworkBytes() const {
    size_t bytes = 0;
    const int sectionCount = getNetworkSubChunkCount();
    for (int i = 0; i < sectionCount; i++)
        bytes += mSubChunks[(size_t) (mFirstNetworkSubChunk + i)].copiedBytes();
    return bytes;
}

size_t LevelChunkNetworkSnapshot::copiedBytes() const {
    size_t bytes = 0;
    for (const SubChunk &section: mSections)
        bytes += section.copiedBytes();
    return bytes;
}

// the layout of LevelChunk::encodeNetwork, without its per-section caches
std::string LevelChunkNetworkSnapshot::encode(const BlockNetworkIdMap *blockIds) const {
    BinaryStream stream;
    for (const SubChunk &section: mSections)
        section.writeNetwork(stream, blockIds);
    for (const SubChunk &section: mSections)
        section.writeBiomes(stream, false);
    stream.putByte(0);
    return stream.getBuffer();
}

const std::string &LevelChunk::encodeNetworkAnchor() const {
    _ensureUnpacked();
    if (mNetworkAnchorValid)
        return mNetworkAnchorCache;

    BinaryStream stream;

    const int sectionCount = std::max(1, getNetworkSubChunkCount());

    for (int i = 0; i < sectionCount; i++)
        mSubChunks[mFirstNetworkSubChunk + i].writeBiomes(stream, false);

    // 0xff: the protocol's one-byte marker for 'same biomes as the section below'
    for (int i = sectionCount; i < mNetworkSubChunkLimit; i++)
        stream.putByte(SubChunk::BIOME_COPY_PREVIOUS);

    stream.putByte(0);

    mNetworkAnchorCache = stream.getBuffer();
    mNetworkAnchorValid = true;

    return mNetworkAnchorCache;
}

// cached per section until a block changes: the same bytes go to every player loading the chunk
const std::string &LevelChunk::encodeSubChunkNetwork(int index) const {
    _ensureUnpacked();
    static const std::string empty;

    if (index < 0 || index >= SUB_CHUNK_COUNT)
        return empty;

    // most chunks are encoded once: the cache only exists once used
    if (mSubChunkNetworkCache.empty()) {
        mSubChunkNetworkCache.resize(SUB_CHUNK_COUNT);
        mSubChunkNetworkValid.assign(SUB_CHUNK_COUNT, 0);
    }

    std::string &cached = mSubChunkNetworkCache[(size_t) index];
    if (mSubChunkNetworkValid[(size_t) index] != 0)
        return cached;

    BinaryStream stream;
    mSubChunks[(size_t) index].writeNetwork(stream);

    cached = stream.getBuffer();
    mSubChunkNetworkValid[(size_t) index] = 1;

    return cached;
}

const std::string &LevelChunk::encodeSubChunkNetwork(int index, const BlockNetworkIdMap &blockIds) const {
    _ensureUnpacked();
    static const std::string empty;

    if (index < 0 || index >= SUB_CHUNK_COUNT)
        return empty;

    std::vector<std::string> &sections = mTranslatedSubChunkCache[&blockIds];
    if (sections.empty())
        sections.resize(SUB_CHUNK_COUNT);

    std::string &cached = sections[(size_t) index];
    if (!cached.empty())
        return cached;

    BinaryStream stream;
    mSubChunks[(size_t) index].writeNetwork(stream, &blockIds);
    cached = stream.getBuffer();
    return cached;
}

const LevelChunkSkyHeights &LevelChunk::getSkyHeights() const {
    _ensureUnpacked();
    if (mSkyHeightsValid)
        return mSkyHeightsCache;

    LevelChunkSkyHeights heights{std::vector<int32_t>((size_t) 256, MIN_Y), std::vector<int32_t>((size_t) 256, MIN_Y)};
    size_t remaining = heights.mRender.size();

    for (int index = SUB_CHUNK_COUNT - 1; index >= 0 && remaining > 0; index--) {
        const SubChunk &subChunk = mSubChunks[(size_t) index];
        if (subChunk.isEmpty())
            continue;

        const int32_t baseY = MIN_Y + index * 16;
        const bool waterlogged = !subChunk.isLayerEmpty(1);

        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) {
                const size_t slot = (size_t) ((z << 4) | x);
                int32_t &light = heights.mLight[slot];
                int32_t &render = heights.mRender[slot];
                if (render != MIN_Y)
                    continue;

                for (int localY = 15; localY >= 0; localY--) {
                    const BlockState &block = subChunk.getBlock(x, localY, z);
                    const BlockState &extra = waterlogged ? subChunk.getBlock(x, localY, z, 1) : block;
                    const bool blockHolds = holdsSkyLight(block);
                    const bool extraHolds = holdsSkyLight(extra);
                    if (!blockHolds && !extraHolds)
                        continue;

                    if (light == MIN_Y)
                        light = baseY + localY + 1;
                    if ((blockHolds && !LiquidView(block).isWater()) || (extraHolds && !LiquidView(extra).isWater())) {
                        render = baseY + localY + 1;
                        remaining--;
                        break;
                    }
                }
            }
        }
    }

    const auto light = std::minmax_element(heights.mLight.begin(), heights.mLight.end());
    const auto render = std::minmax_element(heights.mRender.begin(), heights.mRender.end());
    heights.mLightMin = *light.first;
    heights.mLightMax = *light.second;
    heights.mRenderMin = *render.first;
    heights.mRenderMax = *render.second;
    mSkyHeightsCache = std::move(heights);
    mSkyHeightsValid = true;

    return mSkyHeightsCache;
}

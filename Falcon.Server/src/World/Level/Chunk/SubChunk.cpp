#include "World/Level/Chunk/SubChunk.h"

#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Core/BlockState/BlockStateUpgradeSchema.h"
#include "Core/Debug/BedrockLog.h"
#include "World/Level/Storage/BlockStateUpgrades.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryDataException.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/LiquidView.h"

#include <algorithm>
#include <bit>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
    // pointers first, over the whole palette: nearly every state written is the interned one, and comparing by value
    // reads the name and every state of each entry it passes
    size_t findInPalette(const std::vector<const BlockState *> &palette, const BlockState &state) {
        for (size_t i = 0; i < palette.size(); i++) {
            if (palette[i] == &state)
                return i;
        }
        for (size_t i = 0; i < palette.size(); i++) {
            if (*palette[i] == state)
                return i;
        }
        return palette.size();
    }

    // 3-bit palettes use nibbles in memory, 5- and 6-bit palettes use bytes
    template<int Bits, int SourceBits>
    void putNarrowIndexWords(BinaryStream &stream, const std::vector<uint32_t> &words) {
        constexpr int perWord = 32 / Bits;
        constexpr int fullWords = SubChunk::BLOCK_COUNT / perWord;
        constexpr int tail = SubChunk::BLOCK_COUNT % perWord;
        const auto *bytes = reinterpret_cast<const unsigned char *>(words.data());
        const auto pack = [&](int first, int count) {
            uint32_t packed = 0;
            for (int slot = 0; slot < count; ++slot) {
                const int bit = (first + slot) * SourceBits;
                const uint32_t index = (bytes[bit / 8] >> (bit % 8)) & ((1u << SourceBits) - 1u);
                packed |= index << (slot * Bits);
            }
            return packed;
        };

        uint32_t packed[fullWords + (tail != 0)];
        for (int word = 0; word < fullWords; ++word)
            packed[word] = pack(word * perWord, perWord);
        if constexpr (tail != 0)
            packed[fullWords] = pack(fullWords * perWord, tail);
        stream.put(packed, sizeof(packed));
    }

    // one write: encoding runs on the main thread for every streamed chunk; byte by byte cost most of a tick
    // with many players loading terrain
    void putIndexWords(BinaryStream &stream, const PaletteIndices &indices, int bitsPerBlock) {
        const int blocksPerWord = 32 / bitsPerBlock;
        const int wordCount = (SubChunk::BLOCK_COUNT + blocksPerWord - 1) / blocksPerWord;
        const auto &words = indices.words();
        const bool sameLayout = indices.bitsPerIndex() == (uint32_t) bitsPerBlock
                                && words.size() == (size_t) wordCount;
        if constexpr (std::endian::native == std::endian::little) {
            if (sameLayout) {
                stream.put(words.data(), words.size() * sizeof(uint32_t));
                return;
            }
            if (bitsPerBlock == 3 && indices.bitsPerIndex() == 4 && words.size() == SubChunk::BLOCK_COUNT / 8)
                return putNarrowIndexWords<3, 4>(stream, words);
            if (indices.bitsPerIndex() == 8 && words.size() == SubChunk::BLOCK_COUNT / 4) {
                if (bitsPerBlock == 5)
                    return putNarrowIndexWords<5, 8>(stream, words);
                if (bitsPerBlock == 6)
                    return putNarrowIndexWords<6, 8>(stream, words);
            }
        }

        std::string bytes((size_t) wordCount * 4, '\0');
        if (words.empty()) {
            stream.put(bytes);
            return;
        }

        int blockIndex = 0;
        for (int word = 0; word < wordCount; word++) {
            uint32_t packed = 0;
            if (sameLayout) {
                packed = words[(size_t) word];
            } else {
                for (int slot = 0; slot < blocksPerWord && blockIndex < SubChunk::BLOCK_COUNT; slot++) {
                    packed |= ((uint32_t) indices[(size_t) blockIndex]) << (slot * bitsPerBlock);
                    blockIndex++;
                }
            }
            bytes[(size_t) word * 4] = (char) (packed & 0xff);
            bytes[(size_t) word * 4 + 1] = (char) ((packed >> 8) & 0xff);
            bytes[(size_t) word * 4 + 2] = (char) ((packed >> 16) & 0xff);
            bytes[(size_t) word * 4 + 3] = (char) (packed >> 24);
        }
        stream.put(bytes);
    }

    template<int Bits>
    uint16_t decodeIndices(ReadOnlyBinaryStream &stream, uint16_t *values, int bits) {
        const int width = Bits == 0 ? bits : Bits;
        const int perWord = 32 / width;
        const uint32_t mask = (1u << width) - 1u;
        uint16_t largest = 0;
        int index = 0;
        while (index < SubChunk::BLOCK_COUNT) {
            const uint32_t word = stream.getLInt();
            for (int slot = 0; slot < perWord && index < SubChunk::BLOCK_COUNT; ++slot) {
                const uint16_t value = (uint16_t) ((word >> (slot * width)) & mask);
                values[index++] = value;
                largest = std::max(largest, value);
            }
        }
        return largest;
    }

    template<int Bits>
    uint16_t readPackedIndices(ReadOnlyBinaryStream &stream, PaletteIndices &blocks) {
        constexpr int perWord = 32 / Bits;
        constexpr int count = SubChunk::BLOCK_COUNT / perWord;
        uint32_t words[count];
        uint32_t largest = 0;
        for (int i = 0; i < count; ++i) {
            const uint32_t word = stream.getLInt();
            words[i] = word;
            if constexpr (Bits == 1) {
                largest |= word != 0;
            } else {
                for (int slot = 0; slot < perWord; ++slot)
                    largest = std::max(largest, (word >> (slot * Bits)) & ((1u << Bits) - 1u));
            }
        }
        blocks.assignPacked(SubChunk::BLOCK_COUNT, Bits, words, (uint16_t) largest);
        return (uint16_t) largest;
    }

    uint16_t readIndexWords(ReadOnlyBinaryStream &stream, PaletteIndices &blocks, int bits) {
        // a truncated layer must leave the same partial indices when the stream throws
        if (stream.getRemainingLength() >= (size_t) SubChunk::BLOCK_COUNT * bits / 8) {
            switch (bits) {
                case 1: return readPackedIndices<1>(stream, blocks);
                case 2: return readPackedIndices<2>(stream, blocks);
                case 4: return readPackedIndices<4>(stream, blocks);
                case 8: return readPackedIndices<8>(stream, blocks);
                case 16: return readPackedIndices<16>(stream, blocks);
            }
        }

        const int perWord = 32 / bits;
        const int count = (SubChunk::BLOCK_COUNT + perWord - 1) / perWord;
        if (stream.getRemainingLength() >= (size_t) count * 4) {
            uint16_t values[SubChunk::BLOCK_COUNT];
            uint16_t largest;
            switch (bits) {
                case 3: largest = decodeIndices<3>(stream, values, bits); break;
                case 5: largest = decodeIndices<5>(stream, values, bits); break;
                case 6: largest = decodeIndices<6>(stream, values, bits); break;
                default: largest = decodeIndices<0>(stream, values, bits); break;
            }
            blocks.assignDecoded(SubChunk::BLOCK_COUNT, values, largest);
            return largest;
        }

        blocks.assign(SubChunk::BLOCK_COUNT, 0);

        const uint32_t mask = (1u << bits) - 1u;
        uint16_t largest = 0;
        int index = 0;
        while (index < SubChunk::BLOCK_COUNT) {
            const uint32_t word = stream.getLInt();
            for (int slot = 0; slot < perWord && index < SubChunk::BLOCK_COUNT; ++slot) {
                const uint16_t value = (uint16_t) ((word >> (slot * bits)) & mask);
                blocks.set(index++, value);
                largest = std::max(largest, value);
            }
        }
        return largest;
    }

    struct InternedStateHash {
        size_t operator()(const BlockState &state) const {
            return (size_t) (uint32_t) state.getHash();
        }
    };

    // shared across chunk workers: lazy cached fields filled before publishing
    const BlockState *internState(const BlockState &state) {
        // an unknown block's state already lives for the process; a copy would lose its stored tag
        if (state.getPreserved() != nullptr)
            return &state;
        static std::mutex mutex;
        static std::unordered_set<BlockState, InternedStateHash> states;

        std::lock_guard<std::mutex> lock(mutex);
        auto found = states.find(state);
        if (found == states.end()) {
            found = states.insert(state).first;
            found->getHash();
            BlockLightProperties::packed(*found);
        }
        return &*found;
    }

    // a worker interns the same few feature states over and over: per-thread cache spares the lock
    const BlockState *internStateCached(const BlockState &state) {
        thread_local std::unordered_map<int32_t, std::vector<const BlockState *>> known;

        std::vector<const BlockState *> &candidates = known[state.getHash()];
        for (const BlockState *candidate: candidates) {
            if (candidate == &state || *candidate == state)
                return candidate;
        }

        const BlockState *interned = internState(state);
        candidates.push_back(interned);
        return interned;
    }

    // asked for every section of every ticked chunk each tick: address first, the length check rejects
    // almost every other name
    bool isAir(const BlockState *state, const BlockState *air) {
        return state == air || (state->mName.size() == 13 && state->mName == BlockNames::AIR);
    }

    const BlockState *airState() {
        static const BlockState *air = internState(BlockState(BlockNames::AIR));
        return air;
    }

    // one per distinct stored tag, kept for the process: palettes and packed chunks hold its address
    const BlockState *unknownState(const Tag &stored) {
        struct Preserved {
            explicit Preserved(const Tag &tag) : mTag(tag), mState(BlockNames::INFO_UPDATE) {}

            Tag mTag;
            BlockState mState;
        };
        static std::mutex mutex;
        static std::deque<Preserved> preserved;
        static std::unordered_map<std::string, std::vector<const Preserved *>> byName;

        std::lock_guard<std::mutex> lock(mutex);
        std::vector<const Preserved *> &candidates = byName[stored.getString("name")];
        for (const Preserved *candidate: candidates) {
            if (candidate->mTag == stored)
                return &candidate->mState;
        }
        preserved.emplace_back(stored);
        Preserved &entry = preserved.back();
        entry.mState.preserve(&entry.mTag);
        entry.mState.getHash();
        BlockLightProperties::packed(entry.mState);
        candidates.push_back(&entry);
        return &entry.mState;
    }
}

const BlockState *SubChunk::intern(const BlockState &state) {
    return internStateCached(state);
}

SubChunk::SubChunk(int8_t y) : mY(y) {
    mPalette.push_back(airState());
    mBiomePalette.push_back(1);
}

uint16_t SubChunk::_biomePaletteIndexFor(uint32_t biomeId) {
    for (size_t i = 0; i < mBiomePalette.size(); i++) {
        if (mBiomePalette[i] == biomeId)
            return (uint16_t) i;
    }

    mBiomePalette.push_back(biomeId);
    return (uint16_t) (mBiomePalette.size() - 1);
}

uint32_t SubChunk::getBiome(int x, int y, int z) const {
    if (mBiomes.empty())
        return mBiomePalette[0];

    return mBiomePalette[mBiomes[_index(x, y, z)]];
}

bool SubChunk::mayHoldBiome(uint32_t biomeId) const {
    return std::find(mBiomePalette.begin(), mBiomePalette.end(), biomeId) != mBiomePalette.end();
}

void SubChunk::setBiome(int x, int y, int z, uint32_t biomeId) {
    const uint16_t index = _biomePaletteIndexFor(biomeId);

    if (mBiomes.empty()) {
        if (index == 0)
            return;

        mBiomes.assign(BLOCK_COUNT, 0);
    }

    mBiomes.set(_index(x, y, z), index);
}

void SubChunk::setGeneratedBiomes(const std::array<uint32_t, BLOCK_COUNT> &biomes) {
    // keep the existing width and palette when regenerating a populated section
    if (!mBiomes.empty()) {
        for (size_t i = 0; i < biomes.size(); ++i)
            mBiomes.set(i, _biomePaletteIndexFor(biomes[i]));
        return;
    }

    std::array<uint16_t, BLOCK_COUNT> indices;
    uint16_t largest = 0;
    uint16_t index = 0;
    for (size_t i = 0; i < biomes.size(); ++i) {
        if (i == 0 || biomes[i] != biomes[i - 1])
            index = _biomePaletteIndexFor(biomes[i]);
        indices[i] = index;
        largest = std::max(largest, index);
    }
    if (largest != 0)
        mBiomes.assignDecoded(indices.size(), indices.data(), largest);
}

void SubChunk::fillBiome(uint32_t biomeId) {
    mBiomePalette.assign(1, biomeId);
    mBiomes.clear();
}

// header byte: bits-per-entry << 1 | runtime flag; disk palettes in little-endian ints, network ones
// in varints; a single-entry palette has no index words
void SubChunk::writeBiomes(BinaryStream &stream, bool persistent) const {
    if (mBiomePalette.size() <= 1) {
        stream.putByte((unsigned char) ((0 << 1) | (persistent ? 0 : 1)));

        if (persistent)
            stream.putLInt((uint32_t) mBiomePalette[0]);
        else
            stream.putVarInt((int32_t) mBiomePalette[0]);

        return;
    }

    const int bitsPerBlock = _bitsPerBlock(mBiomePalette.size());

    stream.putByte((unsigned char) ((bitsPerBlock << 1) | (persistent ? 0 : 1)));
    putIndexWords(stream, mBiomes, bitsPerBlock);

    if (persistent) {
        stream.putLInt((uint32_t) mBiomePalette.size());
        for (uint32_t biomeId: mBiomePalette)
            stream.putLInt(biomeId);
        return;
    }

    stream.putVarInt((int32_t) mBiomePalette.size());
    for (uint32_t biomeId: mBiomePalette)
        stream.putVarInt((int32_t) biomeId);
}

void SubChunk::compactBiomes() {
    if (mBiomes.empty())
        return;

    const uint16_t first = mBiomes[0];
    for (int i = 1; i < BLOCK_COUNT; i++) {
        if (mBiomes[i] != first)
            return;
    }

    mBiomePalette.assign(1, mBiomePalette[first]);
    mBiomes.clear();
}

bool SubChunk::readBiomes(ReadOnlyBinaryStream &stream, const SubChunk *previous) {
    const unsigned char header = stream.getByte();
    if (header == BIOME_COPY_PREVIOUS && previous != nullptr) {
        mBiomePalette = previous->mBiomePalette;
        mBiomes = previous->mBiomes;
        return true;
    }

    const int bitsPerBlock = header >> 1;

    if (bitsPerBlock == 0) {
        const uint32_t biomeId = stream.getLInt();
        mBiomePalette.assign(1, biomeId);
        mBiomes.clear();
        return true;
    }

    if (bitsPerBlock > 16)
        return false;

    const uint16_t largest = readIndexWords(stream, mBiomes, bitsPerBlock);
    const uint32_t paletteSize = stream.getLInt();
    if (paletteSize == 0 || paletteSize > BLOCK_COUNT)
        return false;

    mBiomePalette.clear();
    mBiomePalette.reserve(paletteSize);

    for (uint32_t i = 0; i < paletteSize; i++)
        mBiomePalette.push_back(stream.getLInt());

    // words come before the palette: corrupt indices fall back to entry 0 once it is read
    if (largest >= paletteSize) {
        for (int i = 0; i < BLOCK_COUNT; i++) {
            if (mBiomes[i] >= paletteSize)
                mBiomes.set(i, 0);
        }
    }

    compactBiomes();
    return true;
}

// format widths only (no 7, nothing between 8 and 16): entries pack into 32-bit words
int SubChunk::_bitsPerBlock(size_t paletteSize) {
    if (paletteSize <= 2)
        return 1;
    if (paletteSize <= 4)
        return 2;
    if (paletteSize <= 8)
        return 3;
    if (paletteSize <= 16)
        return 4;
    if (paletteSize <= 32)
        return 5;
    if (paletteSize <= 64)
        return 6;
    if (paletteSize <= 256)
        return 8;

    return 16;
}

const BlockState &SubChunk::getBlock(int x, int y, int z) const {
    if (mBlocks.empty())
        return *mPalette[0];

    return *mPalette[mBlocks[_index(x, y, z)]];
}

const BlockState &SubChunk::getBlock(int x, int y, int z, int layer) const {
    if (layer <= 0)
        return getBlock(x, y, z);

    // layer 1 unallocated until used: interned air, like every state a section hands out
    if (mBlocks2.empty())
        return *airState();

    return *mPalette2[mBlocks2[_index(x, y, z)]];
}

uint16_t SubChunk::_paletteIndexFor(const BlockState &state) {
    const size_t found = findInPalette(mPalette, state);
    if (found < mPalette.size())
        return (uint16_t) found;

    mPalette.push_back(internState(state));
    _forgetPaletteQueries();
    return (uint16_t) (mPalette.size() - 1);
}

uint16_t SubChunk::_paletteIndexForLayer1(const BlockState &state) {
    const size_t found = findInPalette(mPalette2, state);
    if (found < mPalette2.size())
        return (uint16_t) found;

    mPalette2.push_back(internState(state));
    _forgetPaletteQueries();
    return (uint16_t) (mPalette2.size() - 1);
}

void SubChunk::setBlock(int x, int y, int z, const BlockState &state) {
    // no indices until a second state: most sections above the terrain stay uniform air
    if (mBlocks.empty()) {
        if (mPalette[0] == &state || *mPalette[0] == state)
            return;

        mBlocks.assign(BLOCK_COUNT, 0);
    }

    const uint16_t index = _paletteIndexFor(state);
    mBlocks.set(_index(x, y, z), index);
    if (mRandomTickPaletteValid && ((mRandomTickPaletteMask >> (index & 63)) & 1) != 0)
        mRandomTickYMask |= (uint16_t) (1u << y);
}

void SubChunk::setBlockColumn(int x, int y, int z, const std::array<const BlockState *, 8> &states) {
    const BlockState *first = states[0];
    if ((y & 7) == 0 && first != nullptr
        && std::all_of(states.begin() + 1, states.end(), [first](const BlockState *state) { return state == first; })) {
        if (mBlocks.empty()) {
            if (mPalette[0] == first || *mPalette[0] == *first)
                return;
            mBlocks.assign(BLOCK_COUNT, 0);
        }
        const uint16_t index = _paletteIndexFor(*first);
        mBlocks.setEight(_index(x, y, z), index);
        if (mRandomTickPaletteValid && ((mRandomTickPaletteMask >> (index & 63)) & 1) != 0)
            mRandomTickYMask |= (uint16_t) (0xffu << y);
        return;
    }

    // one palette lookup per run, in the same order as individual writes
    const BlockState *last = nullptr;
    uint16_t index = 0;
    for (int i = 0; i < 8; ++i) {
        const BlockState *state = states[i];
        if (state == nullptr)
            continue;
        if (state != last) {
            if (mBlocks.empty()) {
                if (mPalette[0] == state || *mPalette[0] == *state)
                    continue;
                mBlocks.assign(BLOCK_COUNT, 0);
            }
            index = _paletteIndexFor(*state);
            last = state;
        }
        mBlocks.set(_index(x, y + i, z), index);
        if (mRandomTickPaletteValid && ((mRandomTickPaletteMask >> (index & 63)) & 1) != 0)
            mRandomTickYMask |= (uint16_t) (1u << (y + i));
    }
}

void SubChunk::setGeneratedBlocks(const std::array<const BlockState *, BLOCK_COUNT> &states) {
    std::array<uint16_t, BLOCK_COUNT> indices;
    uint16_t largest = 0;
    uint16_t index = 0;
    for (size_t i = 0; i < states.size(); ++i) {
        if (i == 0 || states[i] != states[i - 1])
            index = _paletteIndexFor(*states[i]);
        indices[i] = index;
        largest = std::max(largest, index);
    }
    if (largest != 0)
        mBlocks.assignDecoded(indices.size(), indices.data(), largest);
    _forgetPaletteQueries();
}

void SubChunk::fillBlockLayer(int y, const BlockState &state) {
    if (mBlocks.empty()) {
        if (mPalette[0] == &state || *mPalette[0] == state)
            return;

        mBlocks.assign(BLOCK_COUNT, 0);
    }

    const uint16_t index = _paletteIndexFor(state);
    for (int position = y; position < BLOCK_COUNT; position += 16)
        mBlocks.set(position, index);

    if (mRandomTickPaletteValid && ((mRandomTickPaletteMask >> (index & 63)) & 1) != 0)
        mRandomTickYMask |= (uint16_t) (1u << y);
}

void SubChunk::_ensureLayer1() {
    if (!mBlocks2.empty())
        return;

    mPalette2.push_back(airState());
    _forgetPaletteQueries();
    mBlocks2.assign(BLOCK_COUNT, 0);
}

void SubChunk::setBlock(int x, int y, int z, int layer, const BlockState &state) {
    if (layer <= 0) {
        setBlock(x, y, z, state);
        return;
    }

    _ensureLayer1();
    mBlocks2.set(_index(x, y, z), _paletteIndexForLayer1(state));
    mEmptyCache = -1;
}

bool SubChunk::isEmpty() const {
    if (mEmptyCache < 0)
        mEmptyCache = mPalette.size() == 1 && isAir(mPalette[0], airState()) && isLayerEmpty(1) ? 1 : 0;

    return mEmptyCache == 1;
}

bool SubChunk::hasDynamicShapes() const {
    for (const BlockState *state: mPalette) {
        const Block *block = VanillaBlocks::fromState(*state);
        if (block != nullptr && block->hasDynamicShape())
            return true;
    }
    return false;
}

bool SubChunk::paletteMatches(PaletteQuery query, bool (*matches)(const BlockState &)) const {
    int8_t &cached = mPaletteQueries[(size_t) query];
    if (cached < 0) {
        cached = 0;
        for (const std::vector<const BlockState *> *palette: {&mPalette, &mPalette2}) {
            for (const BlockState *state: *palette) {
                if (matches(*state)) {
                    cached = 1;
                    break;
                }
            }
        }
    }

    return cached == 1;
}

bool SubChunk::mayHoldWater() const {
    return paletteMatches(PaletteQuery::Water, [](const BlockState &state) {
        const LiquidView liquid(state);
        return liquid.isWater() || liquid.isBubbleColumn();
    });
}

bool SubChunk::hasRandomTickStates(bool (*mayTick)(const BlockState &)) const {
    if (!mRandomTickPaletteValid) {
        mRandomTickPaletteMask = 0;
        if (mPalette.size() > 64) {
            // A large palette still gets the section-level skip. Individual picks use the normal test.
            if (std::any_of(mPalette.begin(), mPalette.end(), [mayTick](const BlockState *state) {
                    return mayTick(*state);
                }))
                mRandomTickPaletteMask = UINT64_MAX;
        } else {
            for (size_t i = 0; i < mPalette.size(); ++i) {
                if (mayTick(*mPalette[i]))
                    mRandomTickPaletteMask |= uint64_t{1} << i;
            }
        }

        mRandomTickYMask = 0;
        if (mRandomTickPaletteMask == UINT64_MAX || (mBlocks.empty() && (mRandomTickPaletteMask & 1) != 0)) {
            mRandomTickYMask = UINT16_MAX;
        } else if (mRandomTickPaletteMask != 0 && !mBlocks.empty()) {
            // never touch the index storage for picks in air or inert layers
            for (int base = 0; base < BLOCK_COUNT && mRandomTickYMask != UINT16_MAX; base += 16) {
                for (uint32_t ys = (uint16_t) ~mRandomTickYMask; ys != 0; ys &= ys - 1) {
                    const int y = std::countr_zero(ys);
                    if (((mRandomTickPaletteMask >> mBlocks[base + y]) & 1) != 0)
                        mRandomTickYMask |= (uint16_t) (1u << y);
                }
            }
        }
        mRandomTickPaletteValid = true;
    }
    return mRandomTickPaletteMask != 0;
}

bool SubChunk::hasLightEmitter() const {
    for (const BlockState *state: mPalette) {
        if (BlockLightProperties::lightLevel(BlockLightProperties::packed(*state)) > 0)
            return true;
    }

    return false;
}

bool SubChunk::tryUpdateSkyHeights(std::array<int32_t, 256> &heights, int32_t baseY, int32_t minY,
                                   size_t &remaining) const {
    const auto &words = mBlocks.words();
    const size_t count = words.empty() ? 1 : mPalette.size();
    std::array<uint8_t, 256> stops;
    // a few unresolved columns cost less to scan directly than a large palette
    if (count > stops.size() || count > remaining * 4)
        return false;

    size_t blockers = 0;
    for (size_t i = 0; i < count; ++i) {
        stops[i] = BlockLightProperties::holdsSkyLight(BlockLightProperties::packed(*mPalette[i]));
        blockers += stops[i];
    }
    if (blockers == 0)
        return true;
    if (blockers == count) {
        for (int32_t &height: heights) {
            if (height == minY)
                height = baseY + 16;
        }
        remaining = 0;
        return true;
    }

    // the highest set bit locates the top blocker only when zero alone passes skylight
    const uint32_t width = mBlocks.bitsPerIndex();
    if (width <= 2 && !stops[0] && blockers + 1 == count) {
        for (size_t c = 0; c < heights.size(); ++c) {
            if (heights[c] != minY)
                continue;

            const uint32_t column = width == 2 ? words[c] : (words[c / 2] >> ((c & 1) * 16)) & 0xffffu;
            if (column != 0) {
                heights[c] = baseY + 1 + (int) ((std::bit_width(column) - 1) / width);
                --remaining;
            }
        }
        return true;
    }

    for (size_t c = 0; c < heights.size(); ++c) {
        if (heights[c] != minY)
            continue;

        for (int y = 15; y >= 0; --y) {
            if (stops[mBlocks[c * 16 + y]]) {
                heights[c] = baseY + y + 1;
                --remaining;
                break;
            }
        }
    }
    return true;
}

int SubChunk::getHighestBlockY(int x, int z, int minY, int maxY) const {
    if (mBlocks.words().empty())
        return mPalette.front()->mName == BlockNames::AIR ? -1 : maxY;

    const int base = _index(x, 0, z);
    const uint32_t width = mBlocks.bitsPerIndex();
    if (width <= 2 && mPalette.front()->mName == BlockNames::AIR
        && std::none_of(mPalette.begin() + 1, mPalette.end(),
                        [](const BlockState *state) { return state->mName == BlockNames::AIR; })) {
        // a sixteen-block column at this width fits in one storage word
        const uint32_t bit = (uint32_t) base * width;
        const uint32_t mask = UINT32_MAX >> (32 - (maxY + 1) * width);
        const uint32_t column = (mBlocks.words()[bit >> 5] >> (bit & 31)) & mask;
        if (column == 0)
            return -1;
        const int top = (int) ((std::bit_width(column) - 1) / width);
        return top >= minY ? top : -1;
    }

    for (int y = maxY; y >= minY; --y) {
        if (mPalette[mBlocks[base + y]]->mName != BlockNames::AIR)
            return y;
    }
    return -1;
}

bool SubChunk::isLayerEmpty(int layer) const {
    if (layer <= 0) {
        if (mPalette.size() != 1)
            return false;

        return isAir(mPalette[0], airState());
    }

    if (mBlocks2.empty())
        return true;

    const BlockState *air = airState();
    for (int i = 0; i < BLOCK_COUNT; i++) {
        if (!isAir(mPalette2[mBlocks2[i]], air))
            return false;
    }

    return true;
}

void SubChunk::_writeStorage(BinaryStream &stream, bool persistent, const std::vector<const BlockState *> &palette,
                             const PaletteIndices &blocks, const BlockNetworkIdMap *blockIds) const {
    const int bitsPerBlock = _bitsPerBlock(palette.size());

    stream.putByte((unsigned char) ((bitsPerBlock << 1) | (persistent ? 0 : 1)));
    putIndexWords(stream, blocks, bitsPerBlock);

    if (persistent) {
        stream.putLInt((uint32_t) palette.size());
        for (const BlockState *state: palette)
            NbtIo::writeTag(stream, state->toNbt(), NbtVariant::LittleEndian);
        return;
    }

    stream.putVarInt((int32_t) palette.size());
    for (const BlockState *state: palette)
        stream.putVarInt(blockIds == nullptr ? state->getHash() : blockIds->toClient(state->getHash()));
}

void SubChunk::writeNetwork(BinaryStream &stream, const BlockNetworkIdMap *blockIds) const {
    stream.putByte(STORAGE_VERSION);
    stream.putByte(LAYER_COUNT);
    stream.putByte((unsigned char) (signed char) mY);

    _writeStorage(stream, false, mPalette, mBlocks, blockIds);

    if (isLayerEmpty(1))
        _writeEmptyStorage(stream, false, blockIds);
    else
        _writeStorage(stream, false, mPalette2, mBlocks2, blockIds);
}

void SubChunk::cacheStateHashes() const {
    for (const BlockState *state: mPalette)
        state->getHash();
    for (const BlockState *state: mPalette2)
        state->getHash();
}

size_t SubChunk::copiedBytes() const {
    return sizeof(SubChunk) + (mPalette.size() + mPalette2.size()) * sizeof(const BlockState *)
           + mBiomePalette.size() * sizeof(uint32_t)
           + (mBlocks.words().size() + mBlocks2.words().size() + mBiomes.words().size()) * sizeof(uint32_t);
}

void SubChunk::_writeEmptyStorage(BinaryStream &stream, bool persistent, const BlockNetworkIdMap *blockIds) const {
    stream.putByte((unsigned char) ((1 << 1) | (persistent ? 0 : 1)));
    putIndexWords(stream, PaletteIndices(), 1);

    const BlockState air;

    if (persistent) {
        stream.putLInt(1);
        NbtIo::writeTag(stream, air.toNbt(), NbtVariant::LittleEndian);
        return;
    }

    stream.putVarInt(1);
    stream.putVarInt(blockIds == nullptr ? air.getHash() : blockIds->toClient(air.getHash()));
}

void SubChunk::packRaw(std::string &out) const {
    RawPack::put(out, mY);
    RawPack::putVector(out, mPalette);
    mBlocks.packRaw(out);
    RawPack::putVector(out, mPalette2);
    mBlocks2.packRaw(out);
    RawPack::putVector(out, mBiomePalette);
    mBiomes.packRaw(out);
}

bool SubChunk::unpackRaw(RawPack::Reader &in) {
    _forgetPaletteQueries();
    return in.get(mY) && in.getVector(mPalette) && !mPalette.empty() && mBlocks.unpackRaw(in) && in.getVector(mPalette2)
           && mBlocks2.unpackRaw(in) && in.getVector(mBiomePalette) && !mBiomePalette.empty() && mBiomes.unpackRaw(in);
}

void SubChunk::writePersistent(BinaryStream &stream) const {
    stream.putByte(STORAGE_VERSION);
    stream.putByte(LAYER_COUNT);
    stream.putByte((unsigned char) (signed char) mY);

    _writeStorage(stream, true, mPalette, mBlocks, nullptr);

    if (isLayerEmpty(1))
        _writeEmptyStorage(stream, true, nullptr);
    else
        _writeStorage(stream, true, mPalette2, mBlocks2, nullptr);
}

bool SubChunk::_readStorage(ReadOnlyBinaryStream &stream, std::vector<const BlockState *> &palette,
                            PaletteIndices &blocks, PaletteCache *cache) {
    const unsigned char header = stream.getByte();
    const int bitsPerBlock = header >> 1;
    if (bitsPerBlock < 0 || bitsPerBlock > 16)
        return false;

    blocks.assign(BLOCK_COUNT, 0);

    // the game saves a section holding a single block with no indices and no palette size
    uint32_t paletteSize = 1;
    uint16_t largest = 0;
    if (bitsPerBlock > 0) {
        largest = readIndexWords(stream, blocks, bitsPerBlock);
        paletteSize = stream.getLInt();
    }

    if (paletteSize == 0 || paletteSize > BLOCK_COUNT)
        return false;

    palette.clear();
    palette.reserve(paletteSize);

    for (uint32_t i = 0; i < paletteSize; i++) {
        const size_t start = stream.getOffset();
        if (cache != nullptr) {
            // a complete NBT root is self-delimiting: only reuse an exact, previously validated encoding
            for (size_t j = 0; j < cache->size; ++j) {
                const auto &entry = cache->entries[j];
                if (entry.bytes.size() <= stream.getRemainingLength()
                    && stream.getBuffer().compare(start, entry.bytes.size(), entry.bytes) == 0) {
                    stream.setOffset(start + entry.bytes.size());
                    palette.push_back(entry.state);
                    break;
                }
            }
            if (stream.getOffset() != start)
                continue;
        }

        const Tag tag = NbtIo::readTag(stream, NbtVariant::LittleEndian);
        if (!tag.isCompound())
            throw BinaryDataException("a palette entry is no compound");
        const Tag *storedStates = tag.get("states");
        BlockStateData stored(tag.getString("name", "minecraft:air"),
                              storedStates != nullptr && storedStates->isCompound() ? *storedStates : Tag::ofCompound(),
                              tag.getInt("version"));

        bool upgraded = true;
        try {
            stored = BlockStateUpgrades::upgrade(stored);
        } catch (const BlockStateUpgradeException &exception) {
            upgraded = false;
            LOG_WARN(LogAreaID::Level, "Could not upgrade block %s: %s", stored.getName().c_str(), exception.what());
        }

        const std::string &name = stored.getName();
        const Tag *states = &stored.getStates();

        // kept as read, like the game keeps an unknown block type: a pack missing for one start loses nothing
        if (VanillaBlocks::fromIdentifier(name) == nullptr
            && !CustomContentRegistry::getInstance().isCustomBlock(name)) {
            LOG_WARN(LogAreaID::Level, "Kept unknown block %s as %s while loading chunk data", name.c_str(),
                     BlockNames::INFO_UPDATE);
            palette.push_back(unknownState(tag));
            continue;
        }

        palette.push_back(internState(states == nullptr ? BlockState(name) : BlockState(name, *states)));
        const size_t length = stream.getOffset() - start;
        if (cache != nullptr && upgraded && stored.getVersion() > 0 && cache->size < cache->entries.size()
            && length <= 256)
            cache->entries[cache->size++] = {stream.getBuffer().substr(start, length), palette.back()};
    }

    if (largest >= palette.size()) {
        for (int i = 0; i < BLOCK_COUNT; i++) {
            if (blocks[i] >= palette.size())
                blocks.set(i, 0);
        }
    }

    return true;
}

bool SubChunk::readPersistent(ReadOnlyBinaryStream &stream) {
    return _readPersistent(stream, nullptr);
}

bool SubChunk::_readPersistent(ReadOnlyBinaryStream &stream, PaletteCache *cache) {
    const unsigned char version = stream.getByte();
    const unsigned char layers = stream.getByte();

    if (version >= 9)
        mY = (int8_t) stream.getByte();

    if (layers == 0)
        return false;

    _forgetPaletteQueries();
    if (!_readStorage(stream, mPalette, mBlocks, cache))
        return false;

    if (mPalette.size() == 1)
        mBlocks.clear();

    mPalette2.clear();
    mBlocks2.clear();

    if (layers >= 2) {
        std::vector<const BlockState *> palette;
        PaletteIndices blocks;
        if (!_readStorage(stream, palette, blocks, cache))
            return false;

        bool hasContent = false;
        const int checks = palette.size() == 1 ? 1 : BLOCK_COUNT;
        for (int i = 0; i < checks; i++) {
            if (palette[blocks[i]]->mName != BlockNames::AIR) {
                hasContent = true;
                break;
            }
        }

        if (hasContent) {
            mPalette2 = std::move(palette);
            mBlocks2 = std::move(blocks);
        }
    }

    return true;
}

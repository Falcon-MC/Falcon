#include "World/Level/Block/BlockPaletteRegistry.h"

#include "BlockPaletteNbt.h"
#include "Core/Archive/Gzip.h"
#include "Core/Threading/CpuCount.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Protocol/BlockStateHasher.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockState.h"

#include <algorithm>
#include <future>
#include <thread>
#include <utility>

namespace {
    enum class StateKind : uint8_t { Text, Bit, Number };

    struct GameDefault {
        const char *mName;
        const char *mState;
        StateKind mKind;
        const char *mText;
        int32_t mValue;
        bool mScripts;
        bool mCommands;
    };

    // where a bare block name does not give the first states of the palette, measured on BDS 1.26.70 for every block
    const GameDefault GAME_DEFAULTS[] = {
            {"minecraft:amethyst_cluster", "minecraft:block_face", StateKind::Text, "up", 0, true, true},
            {"minecraft:large_amethyst_bud", "minecraft:block_face", StateKind::Text, "up", 0, true, true},
            {"minecraft:medium_amethyst_bud", "minecraft:block_face", StateKind::Text, "up", 0, true, true},
            {"minecraft:small_amethyst_bud", "minecraft:block_face", StateKind::Text, "up", 0, true, true},
            {"minecraft:ice_crystal", "minecraft:block_face", StateKind::Text, "up", 0, true, true},
            {"minecraft:chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:trapped_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:ender_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:exposed_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:weathered_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:oxidized_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:waxed_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:waxed_exposed_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:waxed_weathered_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:waxed_oxidized_copper_chest", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:stonecutter_block", "minecraft:cardinal_direction", StateKind::Text, "north", 0, true, true},
            {"minecraft:small_dripleaf_block", "minecraft:cardinal_direction", StateKind::Text, "east", 0, true, true},
            {"minecraft:small_dripleaf_block", "upper_block_bit", StateKind::Bit, "", 1, true, true},
            {"minecraft:big_dripleaf", "big_dripleaf_head", StateKind::Bit, "", 1, true, true},
            {"minecraft:pointed_dripstone", "hanging", StateKind::Bit, "", 1, true, true},
            {"minecraft:icicle", "hanging", StateKind::Bit, "", 1, true, true},
            {"minecraft:sulfur_spike", "hanging", StateKind::Bit, "", 1, true, true},
            {"minecraft:suspicious_sand", "hanging", StateKind::Bit, "", 1, true, true},
            {"minecraft:suspicious_gravel", "hanging", StateKind::Bit, "", 1, true, true},
            {"minecraft:glow_lichen", "multi_face_direction_bits", StateKind::Number, "", 63, true, true},
            {"minecraft:resin_clump", "multi_face_direction_bits", StateKind::Number, "", 63, false, true},
            {"minecraft:sculk_vein", "multi_face_direction_bits", StateKind::Number, "", 63, false, true},
            {"minecraft:mushroom_stem", "huge_mushroom_bits", StateKind::Number, "", 15, true, true},
            {"minecraft:brown_mushroom_block", "huge_mushroom_bits", StateKind::Number, "", 14, true, false},
            {"minecraft:red_mushroom_block", "huge_mushroom_bits", StateKind::Number, "", 14, true, false},
            {"minecraft:vine", "vine_direction_bits", StateKind::Number, "", 15, false, true},
            {"minecraft:ladder", "facing_direction", StateKind::Number, "", 3, false, true},
            {"minecraft:frame", "facing_direction", StateKind::Number, "", 5, false, true},
            {"minecraft:bed", "head_piece_bit", StateKind::Bit, "", 1, false, true},
            {"minecraft:straw_bed", "head_piece_bit", StateKind::Bit, "", 1, false, true},
            {"minecraft:pale_hanging_moss", "tip", StateKind::Bit, "", 1, false, true},
            {"minecraft:trip_wire", "suspended_bit", StateKind::Bit, "", 1, false, true},
    };

    void write(Tag &states, const GameDefault &entry) {
        if (entry.mKind == StateKind::Text)
            states.putString(entry.mState, entry.mText);
        else if (entry.mKind == StateKind::Bit)
            states.putByte(entry.mState, (int8_t) entry.mValue);
        else
            states.putInt(entry.mState, entry.mValue);
    }

    // the other startup registries load on their own threads meanwhile
    const size_t MAX_PARSE_THREADS = 4;

    struct Cursor {
        const std::string &mBytes;
        size_t mOffset;

        void skip(size_t length) {
            if (mBytes.size() - mOffset < length)
                throw NbtException("Truncated block palette");
            mOffset += length;
        }

        uint32_t readBigEndian(size_t width) {
            const size_t start = mOffset;
            skip(width);
            uint32_t value = 0;
            for (size_t i = 0; i < width; ++i)
                value = (value << 8) | (unsigned char) mBytes[start + i];
            return value;
        }

        size_t readLength() {
            const int32_t length = (int32_t) readBigEndian(4);
            if (length < 0)
                throw NbtException("Invalid block palette length");
            return (size_t) length;
        }
    };

    // walks a value without building it: only finds where each entry ends, NbtIo still parses and checks it
    void skipValue(Cursor &cursor, Tag::Type type, int maxDepth) {
        if (maxDepth < 0)
            throw NbtException("Block palette is too deeply nested");

        switch (type) {
            case Tag::Type::End:
                return;
            case Tag::Type::Byte:
                cursor.skip(1);
                return;
            case Tag::Type::Short:
                cursor.skip(2);
                return;
            case Tag::Type::Int:
            case Tag::Type::Float:
                cursor.skip(4);
                return;
            case Tag::Type::Long:
            case Tag::Type::Double:
                cursor.skip(8);
                return;
            case Tag::Type::ByteArray:
                cursor.skip(cursor.readLength());
                return;
            case Tag::Type::String:
                cursor.skip(cursor.readBigEndian(2));
                return;
            case Tag::Type::IntArray:
                cursor.skip(cursor.readLength() * 4);
                return;
            case Tag::Type::LongArray:
                cursor.skip(cursor.readLength() * 8);
                return;
            case Tag::Type::List: {
                const unsigned char elementType = (unsigned char) cursor.readBigEndian(1);
                if (!Tag::isValidType(elementType))
                    throw NbtException("Invalid block palette tag type");
                const size_t length = cursor.readLength();
                for (size_t i = 0; i < length; ++i)
                    skipValue(cursor, (Tag::Type) elementType, maxDepth - 1);
                return;
            }
            case Tag::Type::Compound:
                for (;;) {
                    const unsigned char childType = (unsigned char) cursor.readBigEndian(1);
                    if (!Tag::isValidType(childType))
                        throw NbtException("Invalid block palette tag type");
                    if ((Tag::Type) childType == Tag::Type::End)
                        return;
                    cursor.skip(cursor.readBigEndian(2));
                    skipValue(cursor, (Tag::Type) childType, maxDepth - 1);
                }
        }
    }

    // consecutive permutations of one block: merged with one lookup instead of one per permutation
    struct BlockRun {
        std::string mName;
        Tag mFirstStates;
        bool mHasNetworkId = false;
        Tag mNetworkId;
        std::vector<Tag> mPermutations;
    };

    std::vector<BlockRun> readRuns(std::string bytes, const EncodingSettings &settings, size_t count) {
        ReadOnlyBinaryStream stream(std::move(bytes));
        stream.setEncodingSettings(settings);
        std::vector<BlockRun> runs;
        for (size_t i = 0; i < count; ++i) {
            Tag entry = NbtIo::readValue(stream, Tag::Type::Compound, NbtVariant::BigEndian, NbtIo::MAX_DEPTH - 2);
            const Tag *nameTag = entry.get("name");
            Tag *statesTag = entry.get("states");
            if (nameTag == nullptr || statesTag == nullptr)
                continue;

            const std::string &name = nameTag->asString();
            if (runs.empty() || runs.back().mName != name) {
                runs.emplace_back();
                BlockRun &run = runs.back();
                run.mName = name;
                run.mFirstStates = *statesTag;
                // read as an int only when the merge keeps it: the first permutation of the whole palette
                if (const Tag *networkIdTag = entry.get("network_id")) {
                    run.mHasNetworkId = true;
                    run.mNetworkId = *networkIdTag;
                }
            }
            // states moved out: no deep copy per permutation
            runs.back().mPermutations.push_back(std::move(*statesTag));
        }
        if (!stream.feof())
            throw NbtException("Block palette entry boundaries do not match");
        return runs;
    }
}

BlockPaletteRegistry::BlockPaletteRegistry() : mLoaded(false) {}

BlockPaletteRegistry &BlockPaletteRegistry::getInstance() {
    static BlockPaletteRegistry instance;
    return instance;
}

bool BlockPaletteRegistry::isLoaded() const {
    return mLoaded;
}

void BlockPaletteRegistry::initialize() {
    if (mLoaded)
        return;

    const std::string compressed((const char *) FalconBlockPaletteData::kBlockPaletteNbt,
                                 FalconBlockPaletteData::kBlockPaletteNbtSize);

    std::string decompressed;
    if (!Gzip::decompress(compressed, decompressed)) {
        LOG_WARN(LogAreaID::Server, "Failed to decompress embedded block palette");
        return;
    }

    ReadOnlyBinaryStream stream(decompressed);

    EncodingSettings trustedSettings;
    trustedSettings.mMaxListSize = 65536;
    stream.setEncodingSettings(trustedSettings);

    BlockPaletteRegistry palette;
    bool hasBlocks = false;
    try {
        if (stream.getByte() != (unsigned char) Tag::Type::Compound)
            throw NbtException("Expected a compound block palette");
        NbtIo::readValue(stream, Tag::Type::String, NbtVariant::BigEndian);

        for (;;) {
            const unsigned char typeId = stream.getByte();
            if (!Tag::isValidType(typeId))
                throw NbtException("Invalid block palette tag type");
            const Tag::Type type = (Tag::Type) typeId;
            if (type == Tag::Type::End)
                break;

            const std::string key = NbtIo::readValue(stream, Tag::Type::String, NbtVariant::BigEndian).asString();
            if (key != "blocks" || type != Tag::Type::List) {
                NbtIo::readValue(stream, type, NbtVariant::BigEndian, NbtIo::MAX_DEPTH - 1);
                continue;
            }

            if (stream.getByte() != (unsigned char) Tag::Type::Compound)
                throw NbtException("Expected compound block palette entries");
            const int32_t count = stream.getSignedInt();
            if (count < 0 || (size_t) count > trustedSettings.mMaxListSize)
                throw NbtException("Invalid block palette list size");
            hasBlocks = true;

            const std::string &bytes = stream.getBuffer();
            std::vector<size_t> offsets((size_t) count + 1);
            Cursor cursor{bytes, stream.getOffset()};
            for (int32_t i = 0; i < count; ++i) {
                offsets[(size_t) i] = cursor.mOffset;
                skipValue(cursor, Tag::Type::Compound, NbtIo::MAX_DEPTH - 2);
            }
            offsets[(size_t) count] = cursor.mOffset;

            // tag building dominates startup: ranges parse on their own threads, merged below in file order
            const size_t parts =
                    std::max<size_t>(1, std::min({MAX_PARSE_THREADS, (size_t) CpuCount::usable(), (size_t) count}));
            std::vector<std::future<std::vector<BlockRun>>> ranges;
            for (size_t part = 0; part < parts; ++part) {
                const size_t first = (size_t) count * part / parts;
                const size_t last = (size_t) count * (part + 1) / parts;
                std::string range = bytes.substr(offsets[first], offsets[last] - offsets[first]);
                ranges.push_back(std::async(part == 0 ? std::launch::deferred : std::launch::async, readRuns,
                                            std::move(range), trustedSettings, last - first));
            }

            for (std::future<std::vector<BlockRun>> &range: ranges) {
                std::vector<BlockRun> runs = range.get();
                for (BlockRun &run: runs) {
                    if (palette.mDefaultStates.find(run.mName) == palette.mDefaultStates.end()) {
                        palette.mBlockNames.push_back(run.mName);
                        palette.mDefaultStates.emplace(run.mName, std::move(run.mFirstStates));
                        if (run.mHasNetworkId)
                            palette.mDefaultNetworkId.emplace(run.mName, run.mNetworkId.asInt());
                    }
                    std::vector<Tag> &permutations = palette.mPermutations[run.mName];
                    if (permutations.empty()) {
                        permutations = std::move(run.mPermutations);
                        continue;
                    }
                    for (Tag &states: run.mPermutations)
                        permutations.push_back(std::move(states));
                }
            }
            stream.setOffset(offsets[(size_t) count]);
        }
    } catch (const std::exception &exception) {
        LOG_WARN(LogAreaID::Server, "Failed to parse block palette: %s", exception.what());
        return;
    }

    if (!hasBlocks) {
        LOG_WARN(LogAreaID::Server, "Embedded block palette is missing blocks list");
        return;
    }

    // the embedded palette predates the crevasse cover
    const std::string brittleIce = BlockNames::BRITTLE_ICE;
    if (!palette.mDefaultStates.contains(brittleIce)) {
        std::vector<Tag> &states = palette.mPermutations[brittleIce];
        for (int32_t age = 0; age <= 3; ++age) {
            Tag state = Tag::ofCompound();
            state.putInt("age", age);
            states.push_back(std::move(state));
        }
        palette.mBlockNames.push_back(brittleIce);
        palette.mDefaultStates.emplace(brittleIce, states.front());
        palette.mDefaultNetworkId.emplace(brittleIce, BlockStateHasher::hash(brittleIce, states.front()));
    }

    for (const GameDefault &entry: GAME_DEFAULTS) {
        const auto first = palette.mDefaultStates.find(entry.mName);
        if (first == palette.mDefaultStates.end())
            continue;
        if (entry.mScripts)
            write(palette.mScriptStates.try_emplace(entry.mName, first->second).first->second, entry);
        if (entry.mCommands)
            write(palette.mCommandStates.try_emplace(entry.mName, first->second).first->second, entry);
    }

    *this = std::move(palette);
    mLoaded = true;
    LOG_INFO(LogAreaID::Server, "Loaded %zu block palette default states", mDefaultStates.size());
}

const Tag *BlockPaletteRegistry::getDefaultStates(const std::string &identifier) const {
    const std::unordered_map<std::string, Tag>::const_iterator found = mDefaultStates.find(identifier);
    if (found == mDefaultStates.end())
        return nullptr;

    return &found->second;
}

const Tag *BlockPaletteRegistry::getScriptStates(const std::string &identifier) const {
    const auto found = mScriptStates.find(identifier);
    return found == mScriptStates.end() ? getDefaultStates(identifier) : &found->second;
}

const Tag *BlockPaletteRegistry::getCommandStates(const std::string &identifier) const {
    const auto found = mCommandStates.find(identifier);
    return found == mCommandStates.end() ? getDefaultStates(identifier) : &found->second;
}

const std::vector<std::string> &BlockPaletteRegistry::getBlockNames() const {
    return mBlockNames;
}

const std::vector<Tag> *BlockPaletteRegistry::getPermutations(const std::string &identifier) const {
    const auto found = mPermutations.find(identifier);
    if (found == mPermutations.end())
        return nullptr;

    return &found->second;
}

bool BlockPaletteRegistry::findState(int32_t networkId, BlockState &out) const {
    if (!mLoaded)
        return false;

    using Permutation = std::pair<const std::string *, const Tag *>;
    // the whole palette is hashed at the first question: few servers ever ask one
    static const std::unordered_map<int32_t, Permutation> byNetworkId = [this] {
        std::unordered_map<int32_t, Permutation> index;
        for (const auto &entry: mPermutations) {
            for (const Tag &states: entry.second)
                index.emplace(BlockStateHasher::hash(entry.first, states), Permutation(&entry.first, &states));
        }
        return index;
    }();
    const auto found = byNetworkId.find(networkId);
    if (found == byNetworkId.end())
        return false;

    out = BlockState(*found->second.first, *found->second.second);
    return true;
}

bool BlockPaletteRegistry::getDefaultNetworkId(const std::string &identifier, int32_t &out) const {
    const std::unordered_map<std::string, int32_t>::const_iterator found = mDefaultNetworkId.find(identifier);
    if (found == mDefaultNetworkId.end())
        return false;

    out = found->second;
    return true;
}

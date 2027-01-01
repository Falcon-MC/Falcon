#include "World/Level/TickRecord.h"

#include "Core/NBT/NbtIo.h"
#include "Core/NBT/Tag.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <exception>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>

namespace {
    constexpr int MAX_DEPTH = 64;
    // the game's guard against a chunk that filled up: past this many, a tick waiting twice is read once
    constexpr size_t MAX_UNCHECKED_TICKS = 2000;

    // little endian NBT walked without copies
    class Cursor {
    public:
        explicit Cursor(std::string_view data) : mData(data) {}

        std::string_view take(size_t size) {
            if (size > mData.size() - mOffset)
                throw std::runtime_error("tick record cut short");
            const std::string_view part = mData.substr(mOffset, size);
            mOffset += size;
            return part;
        }

        uint64_t number(size_t size) {
            const std::string_view bytes = take(size);
            uint64_t value = 0;
            for (size_t i = 0; i < size; ++i)
                value |= (uint64_t) (uint8_t) bytes[i] << (8 * i);
            return value;
        }

        Tag::Type type() {
            const uint8_t id = (uint8_t) number(1);
            if (!Tag::isValidType(id))
                throw std::runtime_error("unknown tag in a tick record");
            return (Tag::Type) id;
        }

        std::string_view text() {
            return take((size_t) number(2));
        }

        size_t length() {
            const int32_t value = (int32_t) number(4);
            if (value < 0)
                throw std::runtime_error("negative length in a tick record");
            return (size_t) value;
        }

        // the bytes of a value, skipped
        std::string_view value(Tag::Type type, int depth = MAX_DEPTH) {
            const size_t start = mOffset;
            if (depth < 0)
                throw std::runtime_error("tick record too deep");
            switch (type) {
                case Tag::Type::End:
                    break;
                case Tag::Type::Byte:
                    take(1);
                    break;
                case Tag::Type::Short:
                    take(2);
                    break;
                case Tag::Type::Int:
                case Tag::Type::Float:
                    take(4);
                    break;
                case Tag::Type::Long:
                case Tag::Type::Double:
                    take(8);
                    break;
                case Tag::Type::String:
                    text();
                    break;
                case Tag::Type::ByteArray:
                    take(length());
                    break;
                case Tag::Type::IntArray:
                    take(length() * 4);
                    break;
                case Tag::Type::LongArray:
                    take(length() * 8);
                    break;
                case Tag::Type::List: {
                    const Tag::Type element = this->type();
                    const size_t size = length();
                    if (element == Tag::Type::End && size > 0)
                        throw std::runtime_error("list of nothing in a tick record");
                    for (size_t i = 0; i < size; ++i)
                        value(element, depth - 1);
                    break;
                }
                case Tag::Type::Compound:
                    for (Tag::Type entry = this->type(); entry != Tag::Type::End; entry = this->type()) {
                        text();
                        value(entry, depth - 1);
                    }
                    break;
            }
            return mData.substr(start, mOffset - start);
        }

    private:
        std::string_view mData;
        size_t mOffset = 0;
    };

    const Block *blockOf(std::string_view state) {
        std::string named("\x0a\0\0", 3);
        named.append(state);
        ReadOnlyBinaryStream stream(named);
        return VanillaBlocks::fromIdentifier(NbtIo::readTag(stream, NbtVariant::LittleEndian).getString("name"));
    }

    void putNumber(std::string &out, size_t offset, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i)
            out[offset + i] = (char) (uint8_t) (value >> (8 * i));
    }

    // one tick of a block, its numbers left to fill in; the keys in the order the game writes them
    struct Pattern {
        std::string mBytes;
        size_t mX = 0;
        size_t mY = 0;
        size_t mZ = 0;
        size_t mTime = 0;
    };

    size_t putField(std::string &out, Tag::Type type, std::string_view name, size_t size) {
        out.push_back((char) type);
        out.push_back((char) name.size());
        out.push_back('\0');
        out.append(name);
        const size_t offset = out.size();
        out.append(size, '\0');
        return offset;
    }

    Pattern patternOf(const Block &block) {
        Pattern pattern;
        pattern.mX = putField(pattern.mBytes, Tag::Type::Int, "x", 4);
        pattern.mY = putField(pattern.mBytes, Tag::Type::Int, "y", 4);
        pattern.mZ = putField(pattern.mBytes, Tag::Type::Int, "z", 4);
        BinaryStream state;
        NbtIo::writeTag(state, block.toBlockState().toNbt(), NbtVariant::LittleEndian, "blockState");
        pattern.mBytes += state.getBuffer();
        pattern.mTime = putField(pattern.mBytes, Tag::Type::Long, "time", 8);
        pattern.mBytes.push_back('\0');
        return pattern;
    }
}

bool TickRecord::read(const std::string &record, std::vector<BlockTickingQueue::Entry> &entries,
                      int64_t &currentTick) {
    entries.clear();
    currentTick = 0;
    bool listed = false;
    try {
        Cursor cursor(record);
        if (cursor.type() != Tag::Type::Compound)
            return false;
        cursor.text();

        // a chunk's ticks are for a few blocks: each state is read once
        std::unordered_map<std::string_view, const Block *> blocks;
        for (Tag::Type type = cursor.type(); type != Tag::Type::End; type = cursor.type()) {
            const std::string_view name = cursor.text();
            if (type == Tag::Type::Int && name == "currentTick") {
                currentTick = (int32_t) cursor.number(4);
                continue;
            }
            if (type != Tag::Type::List || name != "tickList") {
                cursor.value(type);
                continue;
            }

            listed = true;
            const Tag::Type element = cursor.type();
            const size_t size = cursor.length();
            if (element != Tag::Type::Compound) {
                if (element == Tag::Type::End && size > 0)
                    return false;
                for (size_t i = 0; i < size; ++i)
                    cursor.value(element);
                continue;
            }

            const bool checked = size > MAX_UNCHECKED_TICKS;
            std::set<std::tuple<int64_t, int32_t, int32_t, int32_t, const Block *>> known;
            for (size_t i = 0; i < size; ++i) {
                BlockTickingQueue::Entry entry{};
                for (Tag::Type field = cursor.type(); field != Tag::Type::End; field = cursor.type()) {
                    const std::string_view key = cursor.text();
                    if (field == Tag::Type::Int && key == "x") {
                        entry.x = (int32_t) cursor.number(4);
                    } else if (field == Tag::Type::Int && key == "y") {
                        entry.y = (int32_t) cursor.number(4);
                    } else if (field == Tag::Type::Int && key == "z") {
                        entry.z = (int32_t) cursor.number(4);
                    } else if (field == Tag::Type::Long && key == "time") {
                        entry.due = (int64_t) cursor.number(8);
                    } else if (field == Tag::Type::Compound && key == "blockState") {
                        const std::string_view state = cursor.value(field);
                        const auto found = blocks.find(state);
                        entry.block = found != blocks.end() ? found->second
                                                            : blocks.emplace(state, blockOf(state)).first->second;
                    } else {
                        cursor.value(field);
                    }
                }
                if (entry.block == nullptr)
                    continue;
                if (checked && !known.emplace(entry.due, entry.x, entry.y, entry.z, entry.block).second)
                    continue;
                entries.push_back(entry);
            }
        }
    } catch (const std::exception &) {
        entries.clear();
        return false;
    }
    return listed;
}

std::string TickRecord::write(const std::vector<BlockTickingQueue::Entry> &entries, int64_t currentTick) {
    std::string out("\x0a\0\0", 3);
    putNumber(out, putField(out, Tag::Type::List, "tickList", 5), (uint8_t) Tag::Type::Compound, 1);
    putNumber(out, out.size() - 4, entries.size(), 4);

    std::unordered_map<const Block *, Pattern> patterns;
    for (const BlockTickingQueue::Entry &entry: entries) {
        auto found = patterns.find(entry.block);
        if (found == patterns.end())
            found = patterns.emplace(entry.block, patternOf(*entry.block)).first;
        const Pattern &pattern = found->second;
        const size_t start = out.size();
        out += pattern.mBytes;
        putNumber(out, start + pattern.mX, (uint32_t) entry.x, 4);
        putNumber(out, start + pattern.mY, (uint32_t) entry.y, 4);
        putNumber(out, start + pattern.mZ, (uint32_t) entry.z, 4);
        putNumber(out, start + pattern.mTime, (uint64_t) entry.due, 8);
    }

    const size_t tick = putField(out, Tag::Type::Int, "currentTick", 4);
    putNumber(out, tick, (uint32_t) currentTick, 4);
    out.push_back('\0');
    return out;
}

std::string TickRecord::merge(const std::string &first, const std::string &second) {
    if (first.empty() || second.empty())
        return first.empty() ? second : first;

    std::vector<BlockTickingQueue::Entry> entries;
    std::vector<BlockTickingQueue::Entry> added;
    int64_t currentTick = 0;
    int64_t addedTick = 0;
    read(first, entries, currentTick);
    read(second, added, addedTick);
    for (BlockTickingQueue::Entry &entry: added) {
        entry.due += currentTick - addedTick;
        entries.push_back(entry);
    }
    return write(entries, currentTick);
}

void TickRecord::queue(LevelChunk &chunk, int32_t x, int32_t y, int32_t z, const Block *block, int32_t delay) {
    chunk.setPendingTicks(merge(chunk.getPendingTicks(), write({{x, y, z, 0, delay, block}}, 0)));
}

std::string TickRecord::ofChunk(const std::string &record, int32_t chunkX, int32_t chunkZ) {
    if (record.empty())
        return record;

    std::vector<BlockTickingQueue::Entry> entries;
    int64_t currentTick = 0;
    read(record, entries, currentTick);
    std::erase_if(entries, [&](const BlockTickingQueue::Entry &entry) {
        return entry.x >> 4 != chunkX || entry.z >> 4 != chunkZ;
    });
    return entries.empty() ? std::string() : write(entries, currentTick);
}

size_t TickRecord::count(const std::string &record) {
    static const std::string header("\x09\x08\0tickList\x0a", 12);
    const size_t at = record.find(header);
    if (at == std::string::npos)
        return 0;
    try {
        Cursor cursor(std::string_view(record).substr(at + header.size()));
        return cursor.length();
    } catch (const std::exception &) {
        return 0;
    }
}

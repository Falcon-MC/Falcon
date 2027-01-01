#include "World/Level/Structure/McStructure.h"
#include "World/Level/Structure/StructureBlockRotation.h"

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <random>
#include <zlib.h>

namespace {
    Tag readStructureNbt(std::string bytes) {
        // a pack file can contain more than the packet limit of 1536 blocks
        EncodingSettings settings;
        settings.mMaxListSize = bytes.size();
        settings.mMaxByteArraySize = bytes.size();
        settings.mMaxStringLength = 65535;
        ReadOnlyBinaryStream stream(std::move(bytes));
        stream.setEncodingSettings(settings);
        return NbtIo::readTag(stream, NbtVariant::LittleEndian);
    }

    bool inflateStructure(const std::vector<int8_t> &input, Tag &body) {
        constexpr size_t MAX_BYTES = 64u * 1024 * 1024;
        if (input.empty() || input.size() > MAX_BYTES)
            return false;

        z_stream stream{};
        if (inflateInit(&stream) != Z_OK)
            return false;
        struct EndInflate {
            z_stream &mStream;
            ~EndInflate() {
                inflateEnd(&mStream);
            }
        } end{stream};

        stream.next_in = (Bytef *) input.data();
        stream.avail_in = (uInt) input.size();
        std::string bytes;
        Bytef buffer[16384];
        int result;
        do {
            stream.next_out = buffer;
            stream.avail_out = sizeof(buffer);
            result = inflate(&stream, Z_NO_FLUSH);
            const size_t count = sizeof(buffer) - stream.avail_out;
            if ((result != Z_OK && result != Z_STREAM_END) || count > MAX_BYTES - bytes.size())
                return false;
            bytes.append((const char *) buffer, count);
        } while (result != Z_STREAM_END);
        if (stream.avail_in != 0)
            return false;

        try {
            body = readStructureNbt(std::move(bytes));
            return body.isCompound();
        } catch (const std::exception &) {
            return false;
        }
    }

    Tag intList(const Vector3i &value) {
        return Tag::ofList(Tag::Type::Int, {Tag::ofInt(value.x), Tag::ofInt(value.y), Tag::ofInt(value.z)});
    }

    bool readIntList(const Tag *list, Vector3i &out) {
        if (list == nullptr || !list->isList() || list->getList().size() != 3)
            return false;
        const std::vector<Tag> &values = list->getList();
        for (const Tag &value: values) {
            if (value.getType() != Tag::Type::Int)
                return false;
        }
        out = Vector3i(values[0].asInt(), values[1].asInt(), values[2].asInt());
        return true;
    }

    bool sameState(const BlockState &left, const BlockState &right) {
        return left.mName == right.mName && left.mStates == right.mStates;
    }
}

McStructure::McStructure(const Vector3i &size) : mSize(size) {
    size_t volume = 0;
    if (!volumeOf(size, volume))
        mSize = Vector3i(0, 0, 0);
    for (std::vector<int32_t> &layer: mLayers)
        layer.assign(volume, VOID_INDEX);
}

bool McStructure::volumeOf(const Vector3i &size, size_t &volume) {
    volume = 0;
    if (size.x < 0 || size.y < 0 || size.z < 0)
        return false;
    // block entities are keyed by an int32 cell
    const uint64_t cells = (uint64_t) size.x * (uint64_t) size.y;
    if (size.z != 0 && cells > (uint64_t) INT32_MAX / (uint64_t) size.z)
        return false;
    volume = (size_t) (cells * (uint64_t) size.z);
    return true;
}

bool McStructure::contains(const Vector3i &local) const {
    return local.x >= 0 && local.y >= 0 && local.z >= 0 && local.x < mSize.x && local.y < mSize.y && local.z < mSize.z;
}

size_t McStructure::_index(const Vector3i &local) const {
    return ((size_t) local.x * (size_t) mSize.y + (size_t) local.y) * (size_t) mSize.z + (size_t) local.z;
}

int32_t McStructure::_paletteIndex(const BlockState &state) {
    for (size_t index = 0; index < mPalette.size(); ++index) {
        if (sameState(mPalette[index], state))
            return (int32_t) index;
    }
    mPalette.push_back(BlockState(state.mName, state.mStates));
    return (int32_t) mPalette.size() - 1;
}

const BlockState *McStructure::getBlock(const Vector3i &local, int32_t layer) const {
    if (!contains(local) || layer < 0 || layer > 1)
        return nullptr;
    const int32_t index = mLayers[layer][_index(local)];
    return index < 0 || (size_t) index >= mPalette.size() ? nullptr : &mPalette[(size_t) index];
}

void McStructure::setBlock(const Vector3i &local, const BlockState *state, int32_t layer) {
    if (!contains(local) || layer < 0 || layer > 1)
        return;
    const size_t cell = _index(local);
    if (layer == 0 && (!mTickDelays.empty() || !mBlockEntities.empty())) {
        const BlockState *old = getBlock(local);
        if (old == nullptr || state == nullptr || old->mName != state->mName) {
            mTickDelays.erase((int32_t) cell);
            mBlockEntities.erase((int32_t) cell);
        }
    }
    mLayers[layer][cell] = state == nullptr ? VOID_INDEX : _paletteIndex(*state);
}

bool McStructure::isWaterlogged(const Vector3i &local) const {
    const BlockState *overlay = getBlock(local, 1);
    return overlay != nullptr && (overlay->mName == BlockNames::WATER || overlay->mName == "minecraft:flowing_water");
}

const Tag *McStructure::getBlockEntity(const Vector3i &local) const {
    if (!contains(local))
        return nullptr;
    const auto found = mBlockEntities.find((int32_t) _index(local));
    return found == mBlockEntities.end() ? nullptr : &found->second;
}

void McStructure::setBlockEntity(const Vector3i &local, Tag data) {
    if (contains(local))
        mBlockEntities[(int32_t) _index(local)] = std::move(data);
}

Tag McStructure::toNbt() const {
    Tag indices = Tag::ofList(Tag::Type::List);
    for (const std::vector<int32_t> &layer: mLayers) {
        std::vector<Tag> values;
        values.reserve(layer.size());
        for (const int32_t index: layer)
            values.push_back(Tag::ofInt(index));
        indices.addToList(Tag::ofList(Tag::Type::Int, std::move(values)));
    }

    Tag palette = Tag::ofList(Tag::Type::Compound);
    for (const BlockState &state: mPalette)
        palette.addToList(state.toNbt());

    Tag positions = Tag::ofCompound();
    for (const auto &entry: mBlockEntities) {
        Tag data = Tag::ofCompound();
        data.put("block_entity_data", entry.second);
        positions.put(std::to_string(entry.first), std::move(data));
    }
    for (const auto &[cell, delays]: mTickDelays) {
        const std::string key = std::to_string(cell);
        Tag *data = positions.get(key);
        if (data == nullptr) {
            positions.put(key, Tag::ofCompound());
            data = positions.get(key);
        }
        Tag ticks = Tag::ofList(Tag::Type::Compound);
        for (const int32_t delay: delays) {
            Tag tick = Tag::ofCompound();
            tick.putInt("tick_delay", delay);
            ticks.addToList(std::move(tick));
        }
        data->put("tick_queue_data", std::move(ticks));
    }

    Tag defaults = Tag::ofCompound();
    defaults.put("block_palette", std::move(palette));
    defaults.put("block_position_data", std::move(positions));
    Tag palettes = Tag::ofCompound();
    palettes.put("default", std::move(defaults));

    Tag structure = Tag::ofCompound();
    structure.put("block_indices", std::move(indices));
    structure.put("entities", Tag::ofList(Tag::Type::Compound, mEntities));
    structure.put("palette", std::move(palettes));

    Tag root = Tag::ofCompound();
    root.putInt("format_version", FORMAT_VERSION);
    root.put("size", intList(mSize));
    root.put("structure", std::move(structure));
    root.put("structure_world_origin", intList(mWorldOrigin));
    return root;
}

bool McStructure::fromNbt(const Tag &root, McStructure &out) {
    if (!root.isCompound())
        return false;
    Vector3i size;
    const Tag *structure = root.get("structure");
    size_t volume = 0;
    if (!readIntList(root.get("size"), size) || !volumeOf(size, volume) || structure == nullptr)
        return false;

    const bool versionTwo = root.getInt("format_version") == 2;
    const int32_t compression = root.getInt("compression");
    Tag decoded;
    if (compression != 0) {
        // only the structure compound is compressed, the outer tag stays readable
        if (!versionTwo || compression != 1 || structure->getType() != Tag::Type::ByteArray
            || !inflateStructure(structure->asByteArray(), decoded))
            return false;
        structure = &decoded;
    }
    if (!structure->isCompound())
        return false;

    // require a complete layer before allocating from the declared size
    const Tag *indices = structure->get("block_indices");
    bool filled = false;
    if (indices != nullptr && indices->isList()) {
        const auto &layers = indices->getList();
        if (layers.size() > 2)
            return false;
        for (const Tag &layer: layers) {
            if (versionTwo ? layer.getType() != Tag::Type::IntArray : !layer.isList())
                return false;
            const size_t count = versionTwo ? layer.asIntArray().size() : layer.getList().size();
            if (count != volume && (versionTwo || count != 0))
                return false;
            filled = filled || count == volume;
        }
    }
    if (volume > 0 && !filled)
        return false;

    McStructure parsed(size);
    readIntList(root.get("structure_world_origin"), parsed.mWorldOrigin);

    const Tag *palettes = structure->get("palette");
    const Tag *defaults = palettes != nullptr && palettes->isCompound() ? palettes->get("default") : nullptr;
    const Tag *palette = defaults != nullptr && defaults->isCompound() ? defaults->get("block_palette") : nullptr;
    if (palette != nullptr && palette->isList()) {
        for (const Tag &entry: palette->getList()) {
            const Tag *states = entry.isCompound() ? entry.get("states") : nullptr;
            parsed.mPalette.emplace_back(entry.isCompound() ? entry.getString("name", "minecraft:air")
                                                            : "minecraft:air",
                                         states != nullptr && states->isCompound() ? *states : Tag::ofCompound());
        }
    }

    if (indices != nullptr && indices->isList()) {
        const std::vector<Tag> &layers = indices->getList();
        for (size_t layer = 0; layer < 2 && layer < layers.size(); ++layer) {
            const Tag &data = layers[layer];
            if (!versionTwo && data.getList().empty())
                continue;
            for (size_t cell = 0; cell < volume; ++cell) {
                int32_t index = VOID_INDEX;
                if (versionTwo)
                    index = data.asIntArray()[cell];
                else if (data.getList()[cell].getType() == Tag::Type::Int)
                    index = data.getList()[cell].asInt();
                parsed.mLayers[layer][cell] = index < 0 || (size_t) index >= parsed.mPalette.size() ? VOID_INDEX
                                                                                                    : index;
            }
        }
    }

    const Tag *positions = defaults != nullptr && defaults->isCompound() ? defaults->get("block_position_data")
                                                                         : nullptr;
    if (positions != nullptr && positions->isCompound()) {
        const std::vector<std::string> &keys = positions->getKeys();
        const std::vector<Tag> &values = positions->getValues();
        for (size_t index = 0; index < keys.size(); ++index) {
            const Tag &position = values[index];
            if (!position.isCompound())
                continue;
            const std::string &key = keys[index];
            char *end = nullptr;
            const long cell = std::strtol(key.c_str(), &end, 10);
            if (key.empty() || end != key.c_str() + key.size() || cell < 0 || (size_t) cell >= volume)
                continue;
            const Tag *data = position.get("block_entity_data");
            if (data != nullptr && data->isCompound())
                parsed.mBlockEntities[(int32_t) cell] = *data;
            const Tag *ticks = position.get("tick_queue_data");
            if (ticks == nullptr || !ticks->isList() || ticks->getListType() != Tag::Type::Compound)
                continue;
            for (const Tag &tick: ticks->getList())
                parsed.mTickDelays[(int32_t) cell].push_back(tick.getInt("tick_delay"));
        }
    }

    const Tag *entities = structure->get("entities");
    if (entities != nullptr && entities->isList()) {
        for (const Tag &entity: entities->getList()) {
            if (entity.isCompound())
                parsed.mEntities.push_back(entity);
        }
    }

    out = std::move(parsed);
    return true;
}

std::string McStructure::serialize() const {
    BinaryStream stream;
    NbtIo::writeTag(stream, toNbt(), NbtVariant::LittleEndian);
    return stream.getBuffer();
}

// trimmed, a whole base 10 integer as is, else a 31 hash over the code points; empty reads none
bool McStructure::readIntegritySeed(const std::string &text, uint32_t &seed) {
    const char *const blanks = "\t\n\v\f\r ";
    const size_t first = text.find_first_not_of(blanks);
    if (first == std::string::npos)
        return false;
    const std::string trimmed = text.substr(first, text.find_last_not_of(blanks) - first + 1);
    errno = 0;
    char *end = nullptr;
    const long long value = std::strtoll(trimmed.c_str(), &end, 10);
    if (end == trimmed.c_str() + trimmed.size() && errno != ERANGE) {
        seed = (uint32_t) value;
        return true;
    }
    int32_t hash = 0;
    for (size_t at = 0; at < trimmed.size();) {
        const unsigned char lead = (unsigned char) trimmed[at];
        const size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        uint32_t point = length == 1 ? lead : lead & (0x7F >> length);
        for (size_t index = 1; index < length && at + index < trimmed.size(); ++index)
            point = (point << 6) | ((unsigned char) trimmed[at + index] & 0x3F);
        hash = (int32_t) ((uint32_t) point + 31u * (uint32_t) hash);
        at += length;
    }
    seed = (uint32_t) hash;
    return true;
}

bool McStructure::parse(const std::string &bytes, McStructure &out) {
    try {
        return fromNbt(readStructureNbt(bytes), out);
    } catch (const std::exception &) {
        return false;
    }
}

McStructure McStructure::capture(ServerNetworkHandler &owner, Level &level, const Vector3i &from, const Vector3i &to,
                                 bool blocks, bool entities) {
    const Vector3i low(std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z));
    const Vector3i high(std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z));
    McStructure structure(Vector3i(high.x - low.x + 1, high.y - low.y + 1, high.z - low.z + 1));
    structure.mWorldOrigin = low;
    if (blocks || entities)
        owner.loadColumnContents(level, low, high, entities);

    if (blocks) {
        for (int32_t x = low.x; x <= high.x; ++x) {
            for (int32_t y = low.y; y <= high.y; ++y) {
                for (int32_t z = low.z; z <= high.z; ++z) {
                    const Vector3i local(x - low.x, y - low.y, z - low.z);
                    if (y < level.getMinY() || y > level.getMaxY()) {
                        const BlockState air;
                        structure.setBlock(local, &air);
                        continue;
                    }
                    const BlockState state = level.getBlockState(x, y, z);
                    if (state.mName == BlockNames::STRUCTURE_VOID)
                        continue;
                    structure.setBlock(local, &state);
                    const BlockState overlay = level.getBlockStateAtLayer(x, y, z, 1);
                    if (overlay.mName != BlockNames::AIR)
                        structure.setBlock(local, &overlay, 1);
                    const Vector3i position(x, y, z);
                    if (BlockActor *actor = level.getBlockActors().find(position))
                        structure.setBlockEntity(local, actor->saveWithPosition());
                    const int64_t delay = level.getScheduledUpdateDelay(position);
                    if (delay >= 0)
                        structure.mTickDelays[(int32_t) structure._index(local)].push_back(
                                (int32_t) std::min<int64_t>(delay, INT32_MAX));
                }
            }
        }
        const BlockTickingQueue &queue = level.getLiquidPhysics().getScheduledTicks();
        for (int32_t chunkX = low.x >> 4; chunkX <= high.x >> 4; ++chunkX) {
            for (int32_t chunkZ = low.z >> 4; chunkZ <= high.z >> 4; ++chunkZ) {
                const auto *entries = queue.getColumnEntries(chunkX, chunkZ);
                if (entries == nullptr)
                    continue;
                const int64_t tick = queue.getColumnTick(chunkX, chunkZ);
                for (const auto &entry: *entries) {
                    if (entry.x < low.x || entry.x > high.x || entry.y < low.y || entry.y > high.y
                        || entry.z < low.z || entry.z > high.z || entry.block == nullptr)
                        continue;
                    const Vector3i local(entry.x - low.x, entry.y - low.y, entry.z - low.z);
                    const BlockState *primary = structure.getBlock(local);
                    if (primary == nullptr || VanillaBlocks::fromState(*primary) != entry.block)
                        continue;
                    const int32_t delay = (int32_t) std::clamp<int64_t>(entry.due - tick, 0, INT32_MAX);
                    structure.mTickDelays[(int32_t) structure._index(local)].push_back(delay);
                }
            }
        }
    }

    if (entities) {
        const auto inBounds = [&](const Actor &actor) {
            const Vector3f &position = actor.getPosition();
            return actor.isIn(level) && position.x >= (float) low.x && position.x < (float) high.x + 1.0f
                   && position.y >= (float) low.y && position.y < (float) high.y + 1.0f
                   && position.z >= (float) low.z && position.z < (float) high.z + 1.0f;
        };
        for (const auto &entry: owner.getActorMap()) {
            const ServerActor &actor = *entry.second;
            if (actor.isAlive() && inBounds(actor))
                structure.addEntity(actor.saveNbt());
        }
        for (const auto &item: owner.getItemEntities()) {
            if (!item->isRemoved() && inBounds(*item))
                structure.addEntity(item->saveNbt());
        }
    }
    return structure;
}

// a cell stays when the integrity percent beats a draw from a twister seeded with its index plus the
// seed
bool McStructure::_kept(size_t index, float integrity, uint32_t seed) {
    if (integrity == 0.0f)
        return false;
    if (integrity >= 100.0f)
        return true;
    std::mt19937 random((uint32_t) index + seed);
    const float draw = (float) ((double) random() * 2.3283064365386963e-10);
    return integrity > (float) (draw * 100.0);
}

Vector3i McStructure::rotatedSize(int32_t rotation) const {
    return (rotation & 1) != 0 ? Vector3i(mSize.z, mSize.y, mSize.x) : mSize;
}

// mirror then rotate about the pivot, the script's
// pivot being (size - 1) / 2; mirror X flips z, Z flips x
Vector3i McStructure::transform(const Vector3i &local, const PlaceOptions &options) const {
    int32_t x = local.x, z = local.z;
    if (options.mMirror == Mirror::X || options.mMirror == Mirror::XZ)
        z = mSize.z - 1 - z;
    if (options.mMirror == Mirror::Z || options.mMirror == Mirror::XZ)
        x = mSize.x - 1 - x;
    switch (options.mRotation & 3) {
        case 1:
            return Vector3i(mSize.z - 1 - z, local.y, x);
        case 2:
            return Vector3i(mSize.x - 1 - x, local.y, mSize.z - 1 - z);
        case 3:
            return Vector3i(z, local.y, mSize.x - 1 - x);
        default:
            return Vector3i(x, local.y, z);
    }
}

std::optional<Vector3f> McStructure::entityPosition(const Tag &entity, const Vector3i &at,
                                                     const PlaceOptions &options) const {
    const bool mirrorX = options.mMirror == Mirror::Z || options.mMirror == Mirror::XZ;
    const bool mirrorZ = options.mMirror == Mirror::X || options.mMirror == Mirror::XZ;
    const Tag *pos = entity.get("Pos");
    if (pos == nullptr || !pos->isList() || pos->getListType() != Tag::Type::Float
        || pos->getList().size() != 3)
        return std::nullopt;
    const std::vector<Tag> &values = pos->getList();
    // the saved position is the world one: offset from where the structure was taken
    const float lx = values[0].asFloat() - (float) mWorldOrigin.x;
    const float ly = values[1].asFloat() - (float) mWorldOrigin.y;
    const float lz = values[2].asFloat() - (float) mWorldOrigin.z;
    if (!(lx >= 0 && lx < mSize.x && ly >= 0 && ly < mSize.y && lz >= 0 && lz < mSize.z))
        return std::nullopt;
    const float x = mirrorX ? (float) mSize.x - lx : lx;
    const float z = mirrorZ ? (float) mSize.z - lz : lz;
    Vector3f target((float) at.x, (float) at.y + ly, (float) at.z);
    switch (options.mRotation & 3) {
        case 1:
            target.x += (float) mSize.z - z;
            target.z += x;
            break;
        case 2:
            target.x += (float) mSize.x - x;
            target.z += (float) mSize.z - z;
            break;
        case 3:
            target.x += z;
            target.z += (float) mSize.x - x;
            break;
        default:
            target.x += x;
            target.z += z;
            break;
    }
    if ((double) target.x < INT32_MIN || (double) target.x > INT32_MAX
        || (double) target.z < INT32_MIN || (double) target.z > INT32_MAX)
        return std::nullopt;
    return target;
}

void McStructure::place(ServerNetworkHandler &owner, Level &level, const Vector3i &at,
                        const PlaceOptions &options) const {
    const float integrity = std::min(options.mIntegrity * 100.0f, 100.0f);

    if (options.mBlocks) {
        std::vector<Vector3i> immediateUpdates;
        auto &updates = options.mPendingBlockUpdates == nullptr ? immediateUpdates : *options.mPendingBlockUpdates;
        const int64_t layerCells = (int64_t) mSize.x * mSize.z;
        const int64_t cells = options.mCellOrder == nullptr ? layerCells * mSize.y : (int64_t) options.mCellOrder->size();
        const int64_t end = std::min(options.mToCell, cells);
        const BlockState structureVoid(BlockNames::STRUCTURE_VOID);
        for (int64_t index = std::max<int64_t>(0, options.mFromCell); index < end; ++index) {
            const int64_t cell = options.mCellOrder == nullptr ? index : (*options.mCellOrder)[(size_t) index];
            const int64_t inLayer = cell % layerCells;
            const Vector3i local((int32_t) (inLayer / mSize.z), (int32_t) (cell / layerCells),
                                 (int32_t) (inLayer % mSize.z));
            const BlockState *state = getBlock(local);
            if (state == nullptr && options.mKeepStructureVoid)
                state = &structureVoid;
            if (state == nullptr || (state->mName == BlockNames::STRUCTURE_VOID && !options.mKeepStructureVoid)
                || !_kept(_index(local), integrity, options.mSeed))
                continue;
            const Vector3i offset = transform(local, options);
            const Vector3i target(at.x + offset.x, at.y + offset.y, at.z + offset.z);
            if (target.y < level.getMinY() || target.y > level.getMaxY()
                || level.peekBlockPtr(target.x, target.y, target.z) == nullptr)
                continue;

            // the states turn with the structure
            BlockState chosen = StructureBlockRotation::apply(*state, options.mRotation, (int) options.mMirror);
            if (options.mFilter && !options.mFilter(target, chosen))
                continue;
            const bool sameBlockType = chosen.mName == state->mName && state->mName != BlockNames::STRUCTURE_VOID;
            state = &chosen;
            const BlockState replaced = level.getBlockState(target.x, target.y, target.z);
            const BlockState replacedLayer1 = level.getBlockStateAtLayer(target.x, target.y, target.z, 1);
            const bool holdsWater = LiquidPhysicsSystem::getWaterloggingLevel(*state) > 0;
            const bool inWater = options.mKeepWorldWater && replaced.mName == BlockNames::WATER && holdsWater;
            const BlockState *overlay = getBlock(local, 1);
            BlockState water("minecraft:water");
            water.mStates.putInt("liquid_depth", 0);
            const BlockState air;
            const BlockState *layer1 = overlay;
            if (layer1 == nullptr) {
                // the water of a plant or of a waterlogged block stays around a block that can hold it
                if (holdsWater && LiquidView(replacedLayer1).isWater())
                    layer1 = &replacedLayer1;
                else
                    layer1 = inWater || (options.mWaterlogged && holdsWater) ? &water : &air;
            }
            level.getBlockActors().remove(target);
            // cleared first: under air, the water of layer 1 would become the block
            if (*layer1 == air && replacedLayer1 != air)
                level.setBlockStateAtLayer(target.x, target.y, target.z, 1, air);
            level.setBlock(target, *state, false);
            if (level.getOwner() != nullptr)
                updates.push_back(target);
            else
                BlockActionHandler::broadcastBlockUpdate(owner, level, target, *state);

            const bool layer1Changed = replacedLayer1 != *layer1;
            if (level.getBlockStateAtLayer(target.x, target.y, target.z, 1) != *layer1)
                level.setBlockStateAtLayer(target.x, target.y, target.z, 1, *layer1);
            // told even when it stays empty: a client may keep the water it had there around the new block
            if (layer1Changed || (holdsWater && LiquidView(replaced).isWater()))
                BlockActionHandler::broadcastBlockUpdate(owner, level, target, *layer1, 1);

            const auto ticks = mTickDelays.find((int32_t) _index(local));
            if (sameBlockType && ticks != mTickDelays.end()) {
                const BlockState primary = level.getBlockState(target.x, target.y, target.z);
                const LiquidProperties properties = LiquidProperties::of(primary);
                const bool samePrimary = primary.mName == state->mName;
                // the game queues ticks for the placed primary block; flowing liquids become still when written
                const bool sameLiquid = properties.isLiquid()
                                        && properties.material == LiquidProperties::of(*state).material;
                const Block *queued = (samePrimary && properties.ticking) || sameLiquid
                                      ? VanillaBlocks::fromState(primary) : nullptr;
                if (queued != nullptr) {
                    for (const int32_t delay: ticks->second)
                        level.getLiquidPhysics().queueTick(target, queued, std::max(0, delay));
                } else if (samePrimary) {
                    level.cancelUpdate(target);
                    level.scheduleUpdate(target, *std::min_element(ticks->second.begin(), ticks->second.end()));
                }
            }

            const Tag *data = getBlockEntity(local);
            std::unique_ptr<BlockActor> actor = data != nullptr ? BlockActorStore::create(data->getString("id"))
                                                                : nullptr;
            if (actor == nullptr)
                continue;
            Tag moved = *data;
            moved.putInt("x", target.x);
            moved.putInt("y", target.y);
            moved.putInt("z", target.z);
            if (dynamic_cast<ChestBlockActor *>(actor.get()) != nullptr) {
                const auto *chest = VanillaBlocks::getAs<ChestBlock>(chosen.mName);
                if (chest == nullptr)
                    continue;
                std::optional<Vector3i> partnerTarget;
                if (const auto direction = ChestBlockActor::savedPairOffset(*data, mWorldOrigin, local)) {
                    const Vector3i pair(local.x + direction->x, local.y, local.z + direction->z);
                    const BlockState *pairState = getBlock(pair);
                    const Tag *pairData = getBlockEntity(pair);
                    const auto *pairChest = pairState == nullptr ? nullptr
                                                                  : VanillaBlocks::getAs<ChestBlock>(pairState->mName);
                    if (pairChest != nullptr && pairChest->getKind() == chest->getKind() && pairData != nullptr
                        && pairData->getString("id") == ChestBlockActor::BLOCK_ACTOR_ID
                        && _kept(_index(pair), integrity, options.mSeed)
                        && ChestBlockActor::savedPairOffset(*pairData, mWorldOrigin, pair)
                                   == Vector3i(-direction->x, 0, -direction->z)) {
                        const int64_t pairCell = (int64_t) pair.y * layerCells + (int64_t) pair.x * mSize.z + pair.z;
                        const int64_t begin = std::max<int64_t>(0, options.mFromCell);
                        // animated loads keep their pending updates across slices
                        bool included = options.mPendingBlockUpdates != nullptr || (begin <= pairCell && pairCell < end);
                        if (options.mPendingBlockUpdates == nullptr && options.mCellOrder != nullptr) {
                            const auto last = options.mCellOrder->begin() + end;
                            included = std::find(options.mCellOrder->begin() + begin, last, pairCell) != last;
                        }
                        const Vector3i pairOffset = transform(pair, options);
                        const Vector3i placedPair(at.x + pairOffset.x, target.y, at.z + pairOffset.z);
                        if (included && level.isChunkResident(placedPair.x >> 4, placedPair.z >> 4))
                            partnerTarget = placedPair;
                    }
                }
                ChestBlockActor::setSavedPair(moved, partnerTarget);
            }
            actor->setPosition(target);
            actor->loadNbt(moved, owner.getCodecContext());
            actor->loadLootTable(moved);
            actor->loadDynamicProperties(moved);
            actor->loadEntityStorage(moved);
            BlockActor &placed = *actor;
            level.getBlockActors().insert(std::move(actor));
            BlockActionHandler::broadcastBlockActorData(owner, level, placed);
        }
        if (options.mFinishBlockUpdates) {
            // a block may depend on support placed later, including in a different animation slice
            for (const auto &position: updates) {
                level.updateAt(position, BlockUpdateType::Normal);
                level.updateAround(position);
            }
            updates.clear();
        }
    }

    if (!options.mEntities)
        return;
    const bool mirrorX = options.mMirror == Mirror::Z || options.mMirror == Mirror::XZ;
    const bool mirrorZ = options.mMirror == Mirror::X || options.mMirror == Mirror::XZ;
    const auto rotatedYaw = [&](float yaw) {
        if (mirrorX)
            yaw = -yaw;
        if (mirrorZ)
            yaw = 180.0f - yaw;
        return std::remainder(yaw + (float) (options.mRotation & 3) * 90.0f, 360.0f);
    };
    std::unordered_map<int64_t, int64_t> copies;
    std::vector<std::pair<int64_t, int64_t>> rides;
    for (const Tag &entity: mEntities) {
        const std::string identifier = entity.getString("identifier");
        const auto position = entityPosition(entity, at, options);
        if (identifier.empty() || !position)
            continue;
        const Vector3f &target = *position;
        if (target.y < (float) level.getMinY() || target.y >= (float) level.getMaxY() + 1
            || !level.isChunkResident((int32_t) std::floor(target.x) >> 4, (int32_t) std::floor(target.z) >> 4))
            continue;
        Tag data = entity;
        data.remove("UniqueID");
        data.remove("Pos");
        data.remove("LinksTag");
        if (identifier == ItemActor::IDENTIFIER) {
            data.put("Pos", Tag::ofList(Tag::Type::Float,
                                       {Tag::ofFloat(target.x), Tag::ofFloat(target.y), Tag::ofFloat(target.z)}));
            const Tag *rotation = data.get("Rotation");
            const bool hasRotation = rotation != nullptr && rotation->isList()
                                     && rotation->getListType() == Tag::Type::Float && rotation->getList().size() == 2;
            const float yaw = hasRotation ? rotation->getList()[0].asFloat() : 0.0f;
            const float pitch = hasRotation ? rotation->getList()[1].asFloat() : 0.0f;
            data.put("Rotation", Tag::ofList(Tag::Type::Float,
                                            {Tag::ofFloat(rotatedYaw(yaw)), Tag::ofFloat(pitch)}));
            ItemActorHandler::restoreItem(owner, level, data);
            continue;
        }
        auto *copy = owner.spawnActor(level, identifier, target, [&](ServerActor &actor) {
            const int64_t uniqueId = actor.getUniqueId();
            actor.loadNbt(data);
            actor.setUniqueId(uniqueId);
            actor.setPosition(target);
            const Vector3f oldRotation = actor.getRotation();
            const float yaw = rotatedYaw(oldRotation.y);
            actor.setRotation(Vector3f(oldRotation.x, yaw, yaw));
        });
        if (copy == nullptr)
            continue;

        const int64_t copiedId = copy->getUniqueId();
        if (entity.contains("UniqueID", Tag::Type::Long))
            copies.emplace(entity.getLong("UniqueID"), copiedId);
        if (const Tag *links = entity.get("LinksTag"); links != nullptr && links->isList()) {
            for (const Tag &link: links->getList()) {
                if (link.contains("entityID", Tag::Type::Long))
                    rides.emplace_back(copiedId, link.getLong("entityID"));
            }
        }
    }

    for (const auto &[vehicleId, originalRiderId]: rides) {
        const auto found = copies.find(originalRiderId);
        if (found == copies.end())
            continue;
        auto *vehicle = owner.getActor(vehicleId);
        auto *rider = owner.getActor(found->second);
        if (vehicle != nullptr && rider != nullptr)
            RideSystem::mount(owner, *rider, *vehicle, false);
    }
}

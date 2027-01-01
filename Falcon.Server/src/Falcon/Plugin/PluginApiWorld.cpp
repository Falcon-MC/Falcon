#include "Falcon/Plugin/PluginServerApi.h"
#include "Falcon/Plugin/PluginWorldEventData.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "Server/Commands/SetBlockCommand.h"
#include "Core/Json/Json.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Explosion.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginGenerators.h"
#include "Scripting/Binding/ScriptBlockActions.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockTags.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/WorldManager.h"
#include "World/Item/ItemData.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    Vector3f toVector3f(const FalconVec3 &value) {
        return Vector3f((float) value.x, (float) value.y, (float) value.z);
    }

    Vector3i toVector3i(const FalconBlockPos &value) {
        return Vector3i(value.x, value.y, value.z);
    }

    bool isLoaded(Level &value, int32_t x, int32_t z) {
        return value.isChunkResident(x >> 4, z >> 4);
    }

    bool isInside(Level &value, const FalconBlockPos &position) {
        return position.y >= value.getMinY() && position.y <= value.getMaxY()
               && isLoaded(value, position.x, position.z);
    }

    std::string stateValueToJson(const Tag &value) {
        switch (value.getType()) {
            case Tag::Type::Byte:
                return value.asByte() != 0 ? "true" : "false";
            case Tag::Type::Int:
                return std::to_string(value.asInt());
            case Tag::Type::String:
                return "\"" + json::escape(value.asString()) + "\"";
            default:
                return "null";
        }
    }

    bool applyStateValue(Tag &states, const std::string &key, const json::Value &value) {
        Tag *current = states.get(key);
        // 1.5 or a number past the integers is no state, not the whole part of it
        if (current == nullptr || (value.isNumber() && value.number(0.0) != (double) value.integer()))
            return false;

        switch (current->getType()) {
            case Tag::Type::Byte:
                if (value.mType == json::Value::Type::Boolean) {
                    states.put(key, Tag::ofByte(value.mBoolean ? 1 : 0));
                    return true;
                }
                if (!value.isNumber())
                    return false;
                states.put(key, Tag::ofByte((int8_t) value.integer()));
                return true;
            case Tag::Type::Int:
                if (!value.isNumber())
                    return false;
                states.put(key, Tag::ofInt(value.integer()));
                return true;
            case Tag::Type::String:
                if (!value.isString())
                    return false;
                states.put(key, Tag::ofString(value.mString));
                return true;
            default:
                return false;
        }
    }

    bool isKnownPermutation(const std::string &identifier, const Tag &states) {
        if (const std::vector<Tag> *permutations = BlockPaletteRegistry::getInstance().getPermutations(identifier))
            return std::find(permutations->begin(), permutations->end(), states) != permutations->end();

        // the palette only has the blocks of the game
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(identifier);
        if (custom == nullptr)
            return false;
        // state by state: a pack block can have thousands of permutations
        return states.getKeys().size() == custom->mStates.size()
               && std::all_of(custom->mStates.begin(), custom->mStates.end(), [&](const CustomBlockStateValues &state) {
                      const Tag *value = states.get(state.mName);
                      return value != nullptr
                             && std::find(state.mValues.begin(), state.mValues.end(), *value) != state.mValues.end();
                  });
    }

    bool resolveState(const std::string &name, const char *statesJson, BlockState &out) {
        if (!SetBlockCommand::resolveBlock(name, out))
            return false;

        if (statesJson == nullptr)
            return true;

        const std::unique_ptr<json::Value> parsed = json::parse(statesJson);
        if (parsed == nullptr || !parsed->isObject())
            return false;

        for (const auto &entry: parsed->mObject) {
            if (!applyStateValue(out.mStates, entry.first, *entry.second))
                return false;
        }

        return isKnownPermutation(out.mName, out.mStates);
    }

    FalconLevel *serverLevel(FalconDimension dimension) {
        const DimensionType type = Dimension::fromId((int32_t) dimension);
        if ((uint32_t) Dimension::toId(type) != dimension)
            return nullptr;

        return toHandle(&owner().getDimension(type));
    }

    FalconDimension levelDimension(FalconLevel *handle) {
        return (FalconDimension) Dimension::toId(level(handle)->getDimensionType());
    }

    const char *levelName(FalconLevel *handle) {
        return hold(level(handle)->getName());
    }

    const char *levelGetBlock(FalconLevel *handle, FalconBlockPos position) {
        Level *value = level(handle);
        if (!isInside(*value, position))
            return BlockNames::AIR;

        return intern(value->getBlockState(position.x, position.y, position.z).mName);
    }

    std::string blockPropertiesToJson(const BlockState &state) {
        const std::vector<std::string> &keys = state.mStates.getKeys();
        const std::vector<Tag> &values = state.mStates.getValues();

        std::string result = "{";
        for (size_t index = 0; index < keys.size() && index < values.size(); ++index) {
            if (index > 0)
                result += ",";
            result += "\"" + json::escape(keys[index]) + "\":" + stateValueToJson(values[index]);
        }
        result += "}";
        return result;
    }

    const char *levelGetBlockStates(FalconLevel *handle, FalconBlockPos position) {
        Level *value = level(handle);
        if (!isInside(*value, position))
            return hold("{}");

        return hold(blockPropertiesToJson(value->getBlockState(position.x, position.y, position.z)));
    }

    int levelSetBlock(FalconLevel *handle, FalconBlockPos position, const char *name, const char *statesJson) {
        if (name == nullptr)
            return 0;

        Level *value = level(handle);
        if (!isInside(*value, position))
            return 0;

        BlockState state;
        if (!resolveState(withNamespace(name), statesJson, state))
            return 0;

        const Vector3i at = toVector3i(position);
        if (!SetBlockCommand::placeBlock(owner(), *value, at, state, "replace"))
            return 0;

        // a chest or a sign a plugin places holds items or text at once, as one a player places does
        const Block *placed = VanillaBlocks::fromState(state);
        const char *actorId = placed == nullptr ? nullptr : placed->getBlockActorId();
        BlockActorStore &actors = value->getBlockActors();
        if (actorId != nullptr && actors.find(at) == nullptr) {
            if (std::unique_ptr<BlockActor> created = BlockActorStore::create(actorId)) {
                created->setPosition(at);
                actors.insert(std::move(created));
            }
        }
        return 1;
    }

    const char *levelGetBlockLayer(FalconLevel *handle, FalconBlockPos position, uint32_t layer,
                                   const char **statesJson) {
        Level *value = level(handle);
        const Vector3i at = toVector3i(position);
        if (layer > 1 || !isInside(*value, position) || !value->isChunkResident(at.x >> 4, at.z >> 4))
            return nullptr;

        const BlockState state = value->getBlockStateAtLayer(at.x, at.y, at.z, (int) layer);
        if (statesJson != nullptr)
            *statesJson = hold(blockPropertiesToJson(state));
        return intern(state.mName);
    }

    int levelSetBlockLayer(FalconLevel *handle, FalconBlockPos position, uint32_t layer,
                           const char *name, const char *statesJson) {
        if (layer == 0)
            return levelSetBlock(handle, position, name, statesJson);

        Level *value = level(handle);
        const Vector3i at = toVector3i(position);
        if (layer != 1 || name == nullptr || !isInside(*value, position) || !value->isChunkResident(at.x >> 4, at.z >> 4))
            return 0;

        BlockState state;
        if (!resolveState(withNamespace(name), statesJson, state))
            return 0;

        const BlockState previous = value->getBlockStateAtLayer(at.x, at.y, at.z, 1);
        value->setBlockStateAtLayer(at.x, at.y, at.z, 1, state);
        const BlockState current = value->getBlockStateAtLayer(at.x, at.y, at.z, 1);
        if (current != previous)
            BlockActionHandler::broadcastBlockUpdate(owner(), *value, at, current, 1);
        return 1;
    }

    // the hash clients know the state by: Falcon sends every block by it
    uint32_t serverBlockNetworkId(const char *name, const char *statesJson) {
        if (name == nullptr)
            return 0;
        BlockState state;
        if (!resolveState(withNamespace(name), statesJson, state))
            return 0;
        return (uint32_t) state.getHash();
    }

    int playerSendBlock(FalconPlayer *target, FalconBlockPos position, uint32_t layer, const char *name,
                        const char *statesJson) {
        BlockState state;
        if (name == nullptr || !resolveState(withNamespace(name), statesJson, state))
            return 0;
        return BlockActionHandler::sendBlockTo(owner(), *player(target), toVector3i(position), state, layer) ? 1 : 0;
    }

    int playerResetBlock(FalconPlayer *target, FalconBlockPos position) {
        return BlockActionHandler::resetBlockFor(owner(), *player(target), toVector3i(position)) ? 1 : 0;
    }

    int serverItemInfo(const char *identifier, FalconItemInfo *out) {
        if (identifier == nullptr || out == nullptr)
            return 0;
        const std::string name = withNamespace(identifier);
        const ItemData *data = ItemDataTable::find(name);
        if (data == nullptr) {
            const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(name);
            if (custom == nullptr)
                return 0;
            *out = {};
            // the registry moves its items when a plugin adds one
            out->name = intern(custom->mDisplayName);
            out->maxStackSize = (uint32_t) std::max(1, custom->mMaxStackSize);
            out->maxDurability = custom->mMaxDurability;
            out->attackDamage = std::max(0, custom->mDamage);
            out->armorSlot = (uint32_t) custom->mWearableSlot;
            out->armorPoints = custom->mWearableSlot == ArmorSlot::None ? 0 : custom->mProtection;
            // as eating it counts them
            out->nutrition = custom->mIsFood ? custom->mNutrition : 0;
            out->saturation = (float) out->nutrition * custom->mSaturationModifier * 2.0f;
            return 1;
        }
        out->name = data->mName;
        out->maxStackSize = (uint32_t) std::max(1, data->mMaxStackSize);
        out->maxDurability = data->mMaxDurability;
        out->toolType = (uint32_t) data->mToolType;
        out->toolTier = (uint32_t) std::max(0, data->mToolTier);
        out->attackDamage = std::max(0, data->mAttackDamage - ItemData::EMPTY_HAND_DAMAGE);
        out->armorSlot = (uint32_t) data->mArmorSlot;
        out->armorPoints = data->mArmorPoints;
        out->armorToughness = data->mArmorToughness;
        const auto *food = ItemDataTable::getComponents(data->mIdentifier).get<FoodItemComponent>();
        out->nutrition = food == nullptr ? 0 : food->getNutrition();
        out->saturation = food == nullptr ? 0.0f : food->getSaturation();
        return 1;
    }

    int serverBlockInfo(const char *identifier, FalconBlockInfo *out) {
        if (identifier == nullptr || out == nullptr)
            return 0;
        const std::string name = withNamespace(identifier);
        const BlockData *data = BlockDataTable::find(name.c_str());
        if (data == nullptr) {
            const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(name);
            if (custom == nullptr)
                return 0;
            *out = {};
            out->name = intern(custom->mDisplayName);
            out->hardness = custom->mDestroyTime;
            out->blastResistance = custom->mExplosionResistance;
            out->lightEmission = (uint32_t) std::max(0, custom->mLightEmission);
            out->transparent = custom->mLightDampening < 15 ? 1 : 0;
            out->solid = custom->mCollision.mEnabled ? 1 : 0;
            out->maxStackSize = 64;
            return 1;
        }
        out->name = data->mName;
        out->hardness = data->mHardness;
        out->blastResistance = data->mResistance;
        out->toolType = (uint32_t) data->mToolType;
        out->toolTier = (uint32_t) data->mToolTier;
        out->lightEmission = data->mLightEmission;
        out->transparent = data->mTransparent ? 1 : 0;
        out->solid = data->mSolid ? 1 : 0;
        out->flameEncouragement = data->mBurnChance;
        out->flammability = data->mBurnAbility;
        out->maxStackSize = (uint32_t) std::max(1, data->mMaxStackSize);
        return 1;
    }

    int levelBreakBlock(FalconLevel *handle, FalconBlockPos position, int dropItems) {
        Level *value = level(handle);
        if (!isInside(*value, position))
            return 0;

        const BlockState existing = value->getBlockState(position.x, position.y, position.z);
        if (existing.mName == BlockNames::AIR)
            return 0;

        BlockActionHandler::destroyBlockByServer(owner(), *value, toVector3i(position), existing, dropItems != 0,
                                                 ItemStack::air());
        return 1;
    }

    int levelLoadChunk(FalconLevel *handle, int32_t chunkX, int32_t chunkZ) {
        static constexpr int32_t MAX_CHUNK_COORDINATE = 30'000'000 >> 4;
        if (handle == nullptr || chunkX < -MAX_CHUNK_COORDINATE || chunkX > MAX_CHUNK_COORDINATE
            || chunkZ < -MAX_CHUNK_COORDINATE || chunkZ > MAX_CHUNK_COORDINATE)
            return 0;
        level(handle)->getChunk(chunkX, chunkZ);
        return 1;
    }

    int levelIsChunkLoaded(FalconLevel *handle, int32_t chunkX, int32_t chunkZ) {
        return level(handle)->isChunkResident(chunkX, chunkZ) ? 1 : 0;
    }

    int32_t levelMinHeight(FalconLevel *handle) {
        return level(handle)->getMinY();
    }

    int32_t levelMaxHeight(FalconLevel *handle) {
        return level(handle)->getMaxY();
    }

    int levelTopBlockY(FalconLevel *handle, int32_t x, int32_t z, int solidOnly, int32_t *result) {
        Level *value = level(handle);
        if (result == nullptr || !isLoaded(*value, x, z))
            return 0;

        const LevelChunk *chunk = value->peekChunkPtr(x >> 4, z >> 4);
        if (chunk == nullptr)
            return 0;

        for (int32_t y = value->getMaxY(); y >= value->getMinY(); --y) {
            const BlockState &state = chunk->getBlock(x & 15, y, z & 15);
            if (solidOnly != 0 ? Level::isSolid(state) : state.mName != BlockNames::AIR) {
                *result = y;
                return 1;
            }
        }

        return 0;
    }

    int32_t levelHighestBlockY(FalconLevel *handle, int32_t x, int32_t z) {
        int32_t y = level(handle)->getMinY() - 1;
        levelTopBlockY(handle, x, z, 0, &y);
        return y;
    }

    World &worldOf(FalconLevel *handle) {
        return owner().getWorldOf(*level(handle));
    }

    int64_t levelTime(FalconLevel *handle) {
        return worldOf(handle).getOverworld().getTime();
    }

    void levelSetTime(FalconLevel *handle, int64_t time) {
        World &world = worldOf(handle);
        world.getOverworld().setTime(time);
        owner().broadcastWorldTime(world);
    }

    int levelIsRaining(FalconLevel *handle) {
        return worldOf(handle).getOverworld().isRaining() ? 1 : 0;
    }

    void levelSetRaining(FalconLevel *handle, int raining) {
        owner().setRaining(worldOf(handle), raining != 0);
    }

    int levelIsThundering(FalconLevel *handle) {
        return worldOf(handle).getOverworld().isThundering() ? 1 : 0;
    }

    void levelSetThundering(FalconLevel *handle, int thundering) {
        owner().setThundering(worldOf(handle), thundering != 0);
    }

    FalconVec3 levelSpawnPosition(FalconLevel *handle) {
        const Vector3i spawn = level(handle)->getSpawnPosition();
        return FalconVec3{(double) spawn.x, (double) spawn.y, (double) spawn.z};
    }

    int levelSetSpawnPosition(FalconLevel *handle, FalconBlockPos position) {
        if (handle == nullptr)
            return 0;

        Level &target = *level(handle);
        if (position.y < target.getMinY() || position.y > target.getMaxY()
            || position.x < -30'000'000 || position.x > 30'000'000
            || position.z < -30'000'000 || position.z > 30'000'000)
            return 0;

        owner().changeWorldSpawn(target, toVector3i(position));
        return 1;
    }

    FalconEntity *levelSpawnEntity(FalconLevel *handle, const char *identifier, FalconVec3 position) {
        if (identifier == nullptr || !isFinite(position))
            return nullptr;

        ServerActor *spawned = owner().spawnActor(*level(handle), withNamespace(identifier), toVector3f(position));
        if (spawned == nullptr)
            return nullptr;

        return toHandle(static_cast<Actor *>(spawned));
    }

    FalconEntity *levelSpawnItem(FalconLevel *handle, FalconVec3 position, FalconItem *dropped,
                                 const FalconVec3 *motion, int32_t pickupDelay) {
        if (handle == nullptr || dropped == nullptr || !isFinite(position) || (motion != nullptr && !isFinite(*motion)))
            return nullptr;

        // without the network id of the slot it was copied from
        const ItemStack copy = valueOf(dropped);
        if (copy.isAir())
            return nullptr;
        const Vector3f initialMotion = motion == nullptr ? ItemActorHandler::randomDropMotion() : toVector3f(*motion);
        return toHandle(static_cast<Actor *>(owner().dropItem(*level(handle), toVector3f(position), copy,
                                                              initialMotion, pickupDelay)));
    }

    void levelDropItem(FalconLevel *handle, FalconVec3 position, FalconItem *dropped) {
        levelSpawnItem(handle, position, dropped, nullptr, ItemActorHandler::DROP_PICKUP_DELAY);
    }

    void levelStrikeLightning(FalconLevel *handle, FalconVec3 position) {
        if (isFinite(position))
            owner().strikeLightning(*level(handle), toVector3f(position));
    }

    uint32_t serverWorldCount() {
        return (uint32_t) owner().getWorlds().getWorlds().size();
    }

    const char *serverWorldName(uint32_t index) {
        const std::vector<World *> worlds = owner().getWorlds().getWorlds();
        return index < worlds.size() ? hold(worlds[index]->getName()) : nullptr;
    }

    const char *serverDefaultWorldName() {
        return hold(owner().getWorlds().getDefault().getName());
    }

    FalconLevel *worldLevel(const char *name, FalconDimension dimension) {
        World *world = name == nullptr ? nullptr : owner().getWorlds().find(std::string(name));
        const DimensionType type = Dimension::fromId((int32_t) dimension);
        if (world == nullptr || (uint32_t) Dimension::toId(type) != dimension)
            return nullptr;

        return toHandle(&world->getLevel(type));
    }

    int serverLoadWorld(const char *name, int create, const char *seed) {
        if (name == nullptr)
            return 0;

        const int64_t parsed = seed == nullptr || *seed == '\0' ? ServerNetworkHandler::randomSeed()
                                                                : OverworldGenerator::parseSeed(seed);
        return owner().loadWorld(name, create != 0, parsed) != nullptr ? 1 : 0;
    }

    int serverUnloadWorld(const char *name) {
        if (name == nullptr)
            return 0;

        std::string error;
        return owner().unloadWorld(name, error) ? 1 : 0;
    }

    int registerGenerator(FalconPlugin *source, const FalconGeneratorDescriptor *descriptor) {
        return descriptor != nullptr && PluginGenerators::getInstance().add(*plugin(source), *descriptor) ? 1 : 0;
    }

    int serverCreateWorld(const char *name, const char *seed, const char *generator) {
        if (name == nullptr || generator == nullptr)
            return 0;
        const int64_t parsed = seed == nullptr || *seed == '\0' ? ServerNetworkHandler::randomSeed()
                                                                : OverworldGenerator::parseSeed(seed);
        return owner().createWorld(name, parsed, generator) != nullptr ? 1 : 0;
    }

    void levelCreateExplosion(FalconLevel *handle, FalconVec3 position, float power, int breakBlocks) {
        if (!(power > 0.0f) || !std::isfinite(power) || !isFinite(position))
            return;

        // the same bound as an explosion event's size
        Explosion explosion(owner(), *level(handle), toVector3f(position), std::min((double) power, 128.0), nullptr,
                            false);
        if (breakBlocks != 0)
            explosion.explode();
        else
            explosion.explodeWithoutBlocks();
    }
}

std::string PluginWorldEventData::encodeBlock(const BlockState &state) {
    return "{\"identifier\":\"" + json::escape(state.mName) + "\",\"states\":" + blockPropertiesToJson(state) + "}";
}

bool PluginWorldEventData::decodeBlock(const json::Value &value, BlockState &state) {
    if (!value.isObject())
        return false;
    const auto *identifier = value.get("identifier");
    const auto *properties = value.get("states");
    if (identifier == nullptr || !identifier->isString() || properties == nullptr)
        return false;
    if (properties->isString())
        return resolveState(identifier->mString, properties->mString.c_str(), state);
    if (!properties->isObject())
        return false;
    if (!SetBlockCommand::resolveBlock(identifier->mString, state))
        return false;

    for (const auto &entry: properties->mObject) {
        if (!applyStateValue(state.mStates, entry.first, *entry.second))
            return false;
    }
    return isKnownPermutation(state.mName, state.mStates);
}

bool PluginWorldEventData::decodeBlock(const std::string &payload, BlockState &state) {
    const auto value = json::parse(payload);
    return value != nullptr && decodeBlock(*value, state);
}

namespace {
    // a NULL filter, or one from an older header, lets every block through
    bool passes(const FalconBlockFilter *filter, const BlockState &state) {
        if (filter == nullptr || filter->size < sizeof(FalconBlockFilter)
            || (filter->typeCount == 0 && filter->tagCount == 0))
            return true;
        bool listed = false;
        for (uint32_t index = 0; !listed && filter->types != nullptr && index < filter->typeCount; ++index)
            listed = filter->types[index] != nullptr && withNamespace(filter->types[index]) == state.mName;
        for (uint32_t index = 0; !listed && filter->tags != nullptr && index < filter->tagCount; ++index)
            listed = filter->tags[index] != nullptr && BlockTags::has(state, filter->tags[index]);
        return filter->exclude != 0 ? !listed : listed;
    }

    // keeps the loops away from int overflow and a plugin from walking billions of columns
    constexpr int64_t MAX_REGION_SPAN = 65536;

    struct Region {
        Vector3i mLow;
        Vector3i mHigh;

        bool isBounded() const {
            return (int64_t) mHigh.x - mLow.x < MAX_REGION_SPAN && (int64_t) mHigh.z - mLow.z < MAX_REGION_SPAN;
        }
    };

    Region regionOf(const FalconBlockPos &from, const FalconBlockPos &to) {
        return Region{Vector3i(std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)),
                      Vector3i(std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z))};
    }

    bool regionLoaded(Level &value, const Region &region) {
        if (!region.isBounded() || region.mLow.y < value.getMinY() || region.mHigh.y > value.getMaxY())
            return false;
        for (int32_t x = region.mLow.x >> 4; x <= region.mHigh.x >> 4; ++x) {
            for (int32_t z = region.mLow.z >> 4; z <= region.mHigh.z >> 4; ++z) {
                if (!value.isChunkResident(x, z))
                    return false;
            }
        }
        return true;
    }

    // Dimension.fillBlocks: the filter picks the blocks replaced
    int64_t levelFillBlocks(FalconLevel *handle, FalconBlockPos from, FalconBlockPos to, const char *name,
                            const char *statesJson, const FalconBlockFilter *filter) {
        BlockState state;
        if (handle == nullptr || name == nullptr || !resolveState(withNamespace(name), statesJson, state))
            return -1;
        Level &target = *level(handle);
        const Region region = regionOf(from, to);
        if (!regionLoaded(target, region))
            return -1;
        int64_t placed = 0;
        for (int32_t x = region.mLow.x; x <= region.mHigh.x; ++x) {
            for (int32_t y = region.mLow.y; y <= region.mHigh.y; ++y) {
                for (int32_t z = region.mLow.z; z <= region.mHigh.z; ++z) {
                    const BlockState *current = target.peekBlockPtr(x, y, z);
                    if (current == nullptr || !passes(filter, *current))
                        continue;
                    ScriptBlockActions::setBlock(owner(), target, x, y, z, state);
                    placed++;
                }
            }
        }
        return placed;
    }

    int levelCloneBlocks(FalconLevel *handle, FalconBlockPos from, FalconBlockPos to, FalconBlockPos destination,
                         FalconCloneMode mode, const FalconBlockFilter *filter) {
        if (handle == nullptr || mode > FALCON_CLONE_MOVE || !regionOf(from, to).isBounded())
            return 0;
        static const ScriptBlockActions::CloneMode MODES[] = {ScriptBlockActions::CloneMode::Copy,
                                                              ScriptBlockActions::CloneMode::Force,
                                                              ScriptBlockActions::CloneMode::Move};
        const ScriptBlockActions::CloneResult result = ScriptBlockActions::clone(
                owner(), *level(handle), toVector3i(from), toVector3i(to), toVector3i(destination), MODES[mode],
                [filter](const BlockState &state) { return passes(filter, state); });
        return result == ScriptBlockActions::CloneResult::Done ? 1 : 0;
    }

    uint32_t levelGetBlocks(FalconLevel *handle, FalconBlockPos from, FalconBlockPos to,
                            const FalconBlockFilter *filter, FalconBlockPos *positions, uint32_t capacity) {
        if (handle == nullptr)
            return 0;
        Level &target = *level(handle);
        const Region region = regionOf(from, to);
        if (!region.isBounded())
            return 0;
        const int32_t low = std::max(region.mLow.y, target.getMinY());
        const int32_t high = std::min(region.mHigh.y, target.getMaxY());
        uint32_t count = 0;
        for (int64_t x = region.mLow.x; x <= region.mHigh.x; ++x) {
            for (int64_t z = region.mLow.z; z <= region.mHigh.z; ++z) {
                if (!target.isChunkResident((int32_t) x >> 4, (int32_t) z >> 4))
                    continue;
                for (int32_t y = low; y <= high; ++y) {
                    const BlockState *state = target.peekBlockPtr((int32_t) x, y, (int32_t) z);
                    if (state == nullptr || !passes(filter, *state))
                        continue;
                    if (positions != nullptr && count < capacity)
                        positions[count] = FalconBlockPos{(int32_t) x, y, (int32_t) z};
                    count++;
                }
            }
        }
        return count;
    }

    int32_t levelLightLevel(FalconLevel *handle, FalconBlockPos position, int sky) {
        if (handle == nullptr)
            return -1;
        return ScriptBlockActions::lightLevel(*level(handle), toVector3i(position), sky != 0);
    }
}

bool PluginApiHelpers::resolveBlock(const std::string &name, const char *statesJson, BlockState &out) {
    return resolveState(withNamespace(name), statesJson, out);
}

void PluginServerApi::fillWorld(FalconServerApi &api) {
    api.registerGenerator = FALCON_API_GUARD(registerGenerator);
    api.serverCreateWorld = FALCON_API_GUARD(serverCreateWorld);
    api.levelFillBlocks = FALCON_API_GUARD_OR(levelFillBlocks, (int64_t) -1);
    api.levelCloneBlocks = FALCON_API_GUARD(levelCloneBlocks);
    api.levelGetBlocks = FALCON_API_GUARD(levelGetBlocks);
    api.levelLightLevel = FALCON_API_GUARD_OR(levelLightLevel, -1);
    api.serverLevel = FALCON_API_GUARD(serverLevel);
    api.levelDimension = FALCON_API_GUARD(levelDimension);
    api.levelName = FALCON_API_GUARD(levelName);
    api.levelGetBlock = FALCON_API_GUARD(levelGetBlock);
    api.levelGetBlockStates = FALCON_API_GUARD(levelGetBlockStates);
    api.levelSetBlock = FALCON_API_GUARD(levelSetBlock);
    api.levelGetBlockLayer = FALCON_API_GUARD(levelGetBlockLayer);
    api.levelSetBlockLayer = FALCON_API_GUARD(levelSetBlockLayer);
    api.serverBlockNetworkId = FALCON_API_GUARD(serverBlockNetworkId);
    api.playerSendBlock = FALCON_API_GUARD(playerSendBlock);
    api.playerResetBlock = FALCON_API_GUARD(playerResetBlock);
    api.serverItemInfo = FALCON_API_GUARD(serverItemInfo);
    api.serverBlockInfo = FALCON_API_GUARD(serverBlockInfo);
    api.levelBreakBlock = FALCON_API_GUARD(levelBreakBlock);
    api.levelIsChunkLoaded = FALCON_API_GUARD(levelIsChunkLoaded);
    api.levelLoadChunk = FALCON_API_GUARD(levelLoadChunk);
    api.levelHighestBlockY = FALCON_API_GUARD_OR(levelHighestBlockY, std::numeric_limits<int32_t>::min());
    api.levelMinHeight = FALCON_API_GUARD(levelMinHeight);
    api.levelMaxHeight = FALCON_API_GUARD(levelMaxHeight);
    api.levelTopBlockY = FALCON_API_GUARD(levelTopBlockY);
    api.levelTime = FALCON_API_GUARD(levelTime);
    api.levelSetTime = FALCON_API_GUARD(levelSetTime);
    api.levelIsRaining = FALCON_API_GUARD(levelIsRaining);
    api.levelSetRaining = FALCON_API_GUARD(levelSetRaining);
    api.levelIsThundering = FALCON_API_GUARD(levelIsThundering);
    api.levelSetThundering = FALCON_API_GUARD(levelSetThundering);
    api.levelSpawnPosition = FALCON_API_GUARD(levelSpawnPosition);
    api.levelSetSpawnPosition = FALCON_API_GUARD(levelSetSpawnPosition);
    api.levelSpawnEntity = FALCON_API_GUARD(levelSpawnEntity);
    api.levelDropItem = FALCON_API_GUARD(levelDropItem);
    api.levelSpawnItem = FALCON_API_GUARD(levelSpawnItem);
    api.levelStrikeLightning = FALCON_API_GUARD(levelStrikeLightning);
    api.levelCreateExplosion = FALCON_API_GUARD(levelCreateExplosion);
    api.serverWorldCount = FALCON_API_GUARD(serverWorldCount);
    api.serverWorldName = FALCON_API_GUARD(serverWorldName);
    api.serverDefaultWorldName = FALCON_API_GUARD(serverDefaultWorldName);
    api.worldLevel = FALCON_API_GUARD(worldLevel);
    api.serverLoadWorld = FALCON_API_GUARD(serverLoadWorld);
    api.serverUnloadWorld = FALCON_API_GUARD(serverUnloadWorld);
}

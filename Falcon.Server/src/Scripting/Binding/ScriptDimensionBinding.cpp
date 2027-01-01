#include "Scripting/Binding/ScriptApi.h"
#include "Scripting/Binding/ScriptVanillaBlocks.h"
#include "Scripting/Binding/ScriptActorActions.h"
#include "Scripting/Binding/ScriptBlockActions.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/StopSoundPacket.h"
#include "Scripting/Binding/ScriptRayQueries.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Biome/BiomeRegistry.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/Biome/BiomeSearch.h"
#include "World/Level/LevelGen/Feature/ChunkGenerateContext.h"
#include "World/Level/LevelGen/Feature/GenerateFeatureRegistry.h"
#include "World/Level/LevelGen/Feature/GeneratorRoot.h"
#include "World/Level/LevelGen/Feature/Tree/LegacyTreeObject.h"
#include "World/Level/LevelGen/Random/SimpleRandom.h"
#include "World/Level/World.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <unordered_set>

using namespace ScriptValues;

namespace {
    Level &levelOf(JSContext *ctx, JSValueConst thisVal) {
        return ScriptApi::fromContext(ctx)->levelOf(thisVal);
    }

    bool inIntRange(double value) {
        return std::isfinite(value) && value >= (double) INT32_MIN && value < (double) INT32_MAX + 1.0;
    }

    bool readBlockLocation(JSContext *ctx, JSValueConst value, Vector3i &out) {
        double x = 0.0, y = 0.0, z = 0.0;
        if (!readVector3(ctx, value, x, y, z) || !inIntRange(x) || !inIntRange(y) || !inIntRange(z))
            return false;
        out = Vector3i((int32_t) std::floor(x), (int32_t) std::floor(y), (int32_t) std::floor(z));
        return true;
    }

    bool readPoint(JSContext *ctx, JSValueConst value, Vector3f &out) {
        double x = 0.0, y = 0.0, z = 0.0;
        if (!readVector3(ctx, value, x, y, z) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
            return false;
        out = Vector3f((float) x, (float) y, (float) z);
        return true;
    }

    bool inHeight(const Level &level, int32_t y) {
        return y >= level.getMinY() && y <= level.getMaxY();
    }

    // the location checks of the script modules also let the block right above the world through
    bool inWorld(const Level &level, int32_t y) {
        return y >= level.getMinY() && y <= level.getMaxY() + 1;
    }

    bool loaded(Level &level, const Vector3i &position) {
        return level.peekChunkPtr(position.x >> 4, position.z >> 4) != nullptr;
    }

    JSValue typeError(JSContext *ctx) {
        return JS_ThrowTypeError(ctx, "Native type conversion failed.");
    }

    // the requested block as a state: a BlockPermutation, a BlockType or a type id
    bool readBlockArgument(ScriptApi &api, JSValueConst value, BlockState &state) {
        JSContext *ctx = api.context();
        if (api.readPermutation(value, state))
            return true;
        std::string identifier;
        if (JS_IsString(value)) {
            identifier = toString(ctx, value);
        } else if (JS_IsObject(value)) {
            JSValue id = JS_GetPropertyStr(ctx, value, "id");
            identifier = JS_IsString(id) ? toString(ctx, id) : std::string();
            JS_FreeValue(ctx, id);
        }
        if (identifier.empty())
            return false;
        state = ScriptApi::defaultBlockState(ScriptVanillaBlocks::blockTypeOf(identifier));
        return true;
    }

    JSValue dimensionGetHeightRange(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const Level &level = levelOf(ctx, thisVal);
        JSValue range = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, range, "min", JS_NewInt32(ctx, level.getMinY()));
        // the game returns the stored bound: exclusive, the top block is max - 1
        JS_SetPropertyStr(ctx, range, "max", JS_NewInt32(ctx, level.getMaxY() + 1));
        return range;
    }

    // dimension.dimensionName{} in the 26.60 strings: the id fills the braces
    JSValue dimensionGetLocalizationKey(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        return string(ctx, "dimension.dimensionName" + std::to_string(levelOf(ctx, thisVal).getDimensionId()));
    }

    Vector3f normalizedDirection(const Vector3f &direction) {
        const float length = std::sqrt(direction.x * direction.x + direction.y * direction.y
                                       + direction.z * direction.z);
        return length > 0.0f ? Vector3f(direction.x / length, direction.y / length, direction.z / length) : direction;
    }

    JSValue dimensionGetBlockFromRay(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        Vector3f origin, direction;
        if (argc < 2 || !readPoint(ctx, argv[0], origin) || !readPoint(ctx, argv[1], direction))
            return typeError(ctx);
        return ScriptRayQueries::blockFromRay(ctx, levelOf(ctx, thisVal), origin, normalizedDirection(direction),
                                              argc >= 3 ? argv[2] : JS_UNDEFINED);
    }

    JSValue dimensionGetEntitiesFromRay(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        Vector3f origin, direction;
        if (argc < 2 || !readPoint(ctx, argv[0], origin) || !readPoint(ctx, argv[1], direction))
            return typeError(ctx);
        return ScriptRayQueries::entitiesFromRay(ctx, levelOf(ctx, thisVal), origin, normalizedDirection(direction),
                                                 argc >= 3 ? argv[2] : JS_UNDEFINED, nullptr);
    }

    // a vertical ray from just past the block's face: the block itself is never the hit
    // in the world and in a loaded chunk, else the game's error
    JSValue reachable(ScriptApi &api, Level &level, const Vector3f &point) {
        const Vector3i at((int32_t) std::floor(point.x), (int32_t) std::floor(point.y), (int32_t) std::floor(point.z));
        if (!inWorld(level, at.y))
            return api.throwOutOfWorld(at);
        return loaded(level, at) ? JS_UNDEFINED : api.throwUnloadedChunk(at);
    }

    JSValue dimensionGetBlockVertical(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv, int magic) {
        // the block at the location itself counts
        Vector3f origin;
        if (argc < 1 || !readPoint(ctx, argv[0], origin))
            return typeError(ctx);
        const bool up = magic == 0;
        JSValue hit = ScriptRayQueries::blockFromRay(ctx, levelOf(ctx, thisVal), origin,
                                                     Vector3f(0.0f, up ? 1.0f : -1.0f, 0.0f),
                                                     argc >= 2 ? argv[1] : JS_UNDEFINED, true);
        if (!JS_IsObject(hit))
            return hit;
        JSValue block = JS_GetPropertyStr(ctx, hit, "block");
        JS_FreeValue(ctx, hit);
        return block;
    }

    JSValue dimensionLight(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv, int magic) {
        Vector3i at;
        if (argc < 1 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        if (!inHeight(level, at.y) || !loaded(level, at))
            return JS_NewInt32(ctx, magic == 1 || at.y >= level.getMinY() ? 15 : 0);
        // as Block.getLightLevel and getSkyLightLevel
        return JS_NewInt32(ctx, ScriptBlockActions::lightLevel(level, at, magic == 1));
    }

    JSValue dimensionGetTopmostBlock(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Level &level = levelOf(ctx, thisVal);
        if (argc < 1 || !JS_IsObject(argv[0]))
            return typeError(ctx);
        double x = 0.0, z = 0.0;
        JSValue xValue = JS_GetPropertyStr(ctx, argv[0], "x");
        JSValue zValue = JS_GetPropertyStr(ctx, argv[0], "z");
        const bool valid = JS_ToFloat64(ctx, &x, xValue) == 0 && JS_ToFloat64(ctx, &z, zValue) == 0;
        JS_FreeValue(ctx, xValue);
        JS_FreeValue(ctx, zValue);
        if (!valid)
            return typeError(ctx);
        int32_t minHeight = level.getMinY();
        if (argc >= 2 && !JS_IsUndefined(argv[1]))
            JS_ToInt32(ctx, &minHeight, argv[1]);
        const int32_t bx = (int32_t) std::floor(x), bz = (int32_t) std::floor(z);
        if (!loaded(level, Vector3i(bx, 0, bz)))
            return JS_UNDEFINED;
        for (int32_t y = level.getMaxY(); y >= std::max(minHeight, level.getMinY()); --y) {
            const BlockState *state = level.peekBlockPtr(bx, y, bz);
            if (state != nullptr && state->mName != BlockNames::AIR)
                return api->makeBlock(level, bx, y, bz);
        }
        return JS_UNDEFINED;
    }

    // the game reads the chunk's registry; when it
    // finds nothing the game asks the generator's in-memory start cache, which Falcon does not keep
    JSValue dimensionGetGeneratedStructures(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 1 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        if (!inHeight(level, at.y))
            return api->throwOutOfWorld(at);
        const LevelChunk *chunk = level.peekChunkPtr(at.x >> 4, at.z >> 4);
        if (chunk == nullptr)
            return api->throwUnloadedChunk(at);
        JSValue names = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &name: chunk->getStructureBounds().namesAt(at.x, at.y, at.z))
            JS_SetPropertyUint32(ctx, names, index++, JS_NewString(ctx, name.c_str()));
        return names;
    }

    JSValue dimensionIsChunkLoaded(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        Vector3i at;
        if (argc < 1 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        const Level &level = levelOf(ctx, thisVal);
        return JS_NewBool(ctx, inWorld(level, at.y) && loaded(levelOf(ctx, thisVal), at));
    }

    JSValue dimensionSetBlockPermutation(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        BlockState state;
        if (argc < 2 || !readBlockLocation(ctx, argv[0], at) || !api->readPermutation(argv[1], state))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        // out of the world nothing is placed, without an error
        if (!inHeight(level, at.y))
            return JS_UNDEFINED;
        if (!loaded(level, at))
            return api->throwUnloadedChunk(at);
        api->setBlock(level, at.x, at.y, at.z, state);
        return JS_UNDEFINED;
    }

    JSValue dimensionGetEntitiesAtBlockLocation(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 1 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const auto inside = [&at](Actor &candidate) {
            const Vector3f &position = candidate.getPosition();
            return (int32_t) std::floor(position.x) == at.x && (int32_t) std::floor(position.y) == at.y
                   && (int32_t) std::floor(position.z) == at.z;
        };
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (Actor *entity: ScriptActorActions::select(api->host(), &level, ScriptActorActions::Scope::EntitiesAndItems,
                                                       ScriptActorActions::Area(), inside))
            JS_SetPropertyUint32(ctx, array, index++, api->makeEntity(*entity));
        return array;
    }

    JSValue throwUnloadedChunks(ScriptApi &api, size_t unloaded, size_t all) {
        return api.throwError("UnloadedChunksError", "Block Volume contains (" + std::to_string(unloaded)
                                                             + ") unloaded chunk(s) out of (" + std::to_string(all)
                                                             + ").");
    }

    // the volume's locations; unloaded ones throw UnloadedChunksError unless allowed
    bool volumeLocations(ScriptApi &api, Level &level, JSValueConst volume, bool allowUnloaded,
                         std::vector<Vector3i> &locations, JSValue &error) {
        error = JS_UNDEFINED;
        if (!api.readVolume(volume, locations)) {
            error = JS_EXCEPTION;
            return false;
        }
        for (const Vector3i &location: locations) {
            if (!inHeight(level, location.y)) {
                error = api.throwOutOfWorld(location);
                return false;
            }
        }
        if (allowUnloaded)
            return true;
        std::set<std::pair<int32_t, int32_t>> chunks;
        for (const Vector3i &location: locations)
            chunks.emplace(location.x >> 4, location.z >> 4);
        size_t unloaded = 0;
        for (const auto &[x, z]: chunks)
            unloaded += loaded(level, Vector3i(x * 16, 0, z * 16)) ? 0 : 1;
        if (unloaded == 0)
            return true;
        error = throwUnloadedChunks(api, unloaded, chunks.size());
        return false;
    }

    JSValue dimensionGetBlocks(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 2 || !JS_IsObject(argv[0]))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const bool allowUnloaded = argc >= 3 && JS_ToBool(ctx, argv[2]) == 1;
        std::vector<Vector3i> locations;
        JSValue error;
        if (!volumeLocations(*api, level, argv[0], allowUnloaded, locations, error))
            return error;
        std::vector<Vector3i> kept;
        for (const Vector3i &location: locations) {
            const BlockState *state = level.peekBlockPtr(location.x, location.y, location.z);
            if (state != nullptr && ScriptRayQueries::blockPassesFilter(ctx, *state, argv[1]))
                kept.push_back(location);
        }
        return api->makeListVolume(kept);
    }

    JSValue dimensionContainsBlock(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 2 || !JS_IsObject(argv[0]))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const bool allowUnloaded = argc >= 3 && JS_ToBool(ctx, argv[2]) == 1;
        std::vector<Vector3i> locations;
        JSValue error;
        if (!volumeLocations(*api, level, argv[0], allowUnloaded, locations, error))
            return error;
        for (const Vector3i &location: locations) {
            const BlockState *state = level.peekBlockPtr(location.x, location.y, location.z);
            if (state != nullptr && ScriptRayQueries::blockPassesFilter(ctx, *state, argv[1]))
                return JS_TRUE;
        }
        return JS_FALSE;
    }

    JSValue dimensionFillBlocks(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        BlockState state;
        if (argc < 2 || !JS_IsObject(argv[0]) || !readBlockArgument(*api, argv[1], state))
            return typeError(ctx);
        if (JS_IsString(argv[1]) && !ScriptApi::isKnownBlock(state.mName))
            return api->throwError("Error", "Dimension.fillBlocks: Could not resolve passed in block ["
                                                    + toString(ctx, argv[1]) + "].");
        Level &level = levelOf(ctx, thisVal);
        JSValueConst options = argc >= 3 ? argv[2] : JS_UNDEFINED;
        JSValue filter = JS_IsObject(options) ? JS_GetPropertyStr(ctx, options, "blockFilter") : JS_UNDEFINED;
        bool ignoreUnloaded = false;
        if (JS_IsObject(options)) {
            JSValue ignore = JS_GetPropertyStr(ctx, options, "ignoreChunkBoundErrors");
            ignoreUnloaded = JS_ToBool(ctx, ignore) == 1;
            JS_FreeValue(ctx, ignore);
        }
        std::vector<Vector3i> locations;
        JSValue error;
        if (!volumeLocations(*api, level, argv[0], ignoreUnloaded, locations, error)) {
            JS_FreeValue(ctx, filter);
            return error;
        }
        std::vector<Vector3i> placed;
        for (const Vector3i &location: locations) {
            const BlockState *current = level.peekBlockPtr(location.x, location.y, location.z);
            if (current == nullptr
                || (JS_IsObject(filter) && !ScriptRayQueries::blockPassesFilter(ctx, *current, filter)))
                continue;
            api->setBlock(level, location.x, location.y, location.z, state);
            placed.push_back(location);
        }
        JS_FreeValue(ctx, filter);
        return api->makeListVolume(placed);
    }

    JSValue dimensionCloneBlocks(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i begin, end, destination;
        int32_t mode = 0;
        if (argc < 4 || !readBlockLocation(ctx, argv[0], begin) || !readBlockLocation(ctx, argv[1], end)
            || !readBlockLocation(ctx, argv[2], destination) || JS_ToInt32(ctx, &mode, argv[3]) != 0)
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        JSValueConst filter = argc >= 5 ? argv[4] : JS_UNDEFINED;
        // Copy refuses an overlap, Move leaves air, anything else forces the copy
        ScriptBlockActions::CloneMode cloneMode = ScriptBlockActions::CloneMode::Force;
        if (mode == 0)
            cloneMode = ScriptBlockActions::CloneMode::Copy;
        else if (mode == 2)
            cloneMode = ScriptBlockActions::CloneMode::Move;
        const ScriptBlockActions::CloneResult result = ScriptBlockActions::clone(
                api->host(), level, begin, end, destination, cloneMode, [&](const BlockState &state) {
                    return !JS_IsObject(filter) || ScriptRayQueries::blockPassesFilter(ctx, state, filter);
                });
        if (result == ScriptBlockActions::CloneResult::Overlap)
            return api->throwError("Error", "Source and destination can not overlap.");
        if (result == ScriptBlockActions::CloneResult::Unloaded)
        {
            size_t unloaded = 0;
            size_t all = 0;
            for (int32_t x = std::min(begin.x, end.x) >> 4; x <= std::max(begin.x, end.x) >> 4; ++x)
                for (int32_t z = std::min(begin.z, end.z) >> 4; z <= std::max(begin.z, end.z) >> 4; ++z, ++all)
                    unloaded += loaded(level, Vector3i(x * 16, 0, z * 16)) ? 0 : 1;
            return throwUnloadedChunks(*api, unloaded, all);
        }
        return JS_UNDEFINED;
    }

    bool readBool(JSContext *ctx, JSValueConst options, const char *key, bool fallback) {
        if (!JS_IsObject(options))
            return fallback;
        JSValue value = JS_GetPropertyStr(ctx, options, key);
        const bool result = JS_IsUndefined(value) ? fallback : JS_ToBool(ctx, value) == 1;
        JS_FreeValue(ctx, value);
        return result;
    }

    JSValue dimensionCreateExplosion(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3f center;
        double radius = 0.0;
        if (argc < 2 || !readPoint(ctx, argv[0], center) || JS_ToFloat64(ctx, &radius, argv[1]) != 0
            || !std::isfinite(radius))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const JSValue refused = reachable(*api, level, center);
        if (JS_IsException(refused))
            return refused;
        JSValueConst options = argc >= 3 ? argv[2] : JS_UNDEFINED;
        const ServerActor *source = nullptr;
        if (JS_IsObject(options)) {
            JSValue sourceValue = JS_GetPropertyStr(ctx, options, "source");
            source = api->resolveActor(sourceValue);
            JS_FreeValue(ctx, sourceValue);
        }
        Explosion explosion(api->host(), level, center, radius, source, false);
        explosion.setIncendiary(readBool(ctx, options, "causesFire", false));
        if (readBool(ctx, options, "allowUnderwater", false))
            explosion.setInWater(false);
        if (!readBool(ctx, options, "breaksBlocks", true))
            return JS_NewBool(ctx, explosion.explodeWithoutBlocks());
        return JS_NewBool(ctx, explosion.explode());
    }

    JSValue dimensionSetWeather(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsString(argv[0]))
            return typeError(ctx);
        const std::string type = toString(ctx, argv[0]);
        if (type != "Clear" && type != "Rain" && type != "Thunder")
            return typeError(ctx);
        int32_t duration;
        if (argc >= 2 && !JS_IsUndefined(argv[1])) {
            if (JS_ToInt32(ctx, &duration, argv[1]) != 0)
                return typeError(ctx);
        } else {
            // 20 * nextInt(600) + 6000 ticks
            SimpleRandom random((int64_t) std::chrono::steady_clock::now().time_since_epoch().count());
            duration = 20 * random.nextInt(600) + 6000;
        }
        if (duration < 1)
            return api->throwError("ArgumentOutOfBoundsError", "");

        ServerNetworkHandler &host = api->host();
        World &world = host.getWorldOf(levelOf(ctx, thisVal));
        host.setWeather(world, type != "Clear", type == "Thunder", duration);
        return JS_UNDEFINED;
    }

    // the dimension's weather levels: only the overworld has weather
    JSValue dimensionGetWeather(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Level &level = levelOf(ctx, thisVal);
        if (&api->host().getWorldOf(level).getOverworld() != &level)
            return string(ctx, "Clear");
        const float rain = level.getRainLevel();
        if (rain <= 0.2f)
            return string(ctx, "Clear");
        return string(ctx, rain * level.getLightningLevel() > 0.9f ? "Thunder" : "Rain");
    }

    // a stop sound packet to each player of the dimension
    JSValue dimensionStopSound(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv, int all) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (all == 0 && (argc < 1 || !JS_IsString(argv[0])))
            return typeError(ctx);
        StopSoundPacket packet;
        packet.mSoundName = all != 0 ? std::string() : toString(ctx, argv[0]);
        packet.mStoppingAllSound = all != 0;
        packet.mStopMusicLegacy = false;
        Level &level = levelOf(ctx, thisVal);
        for (auto &entry: api->host().getPlayers()) {
            if (entry.second.isSpawned() && entry.second.isIn(level))
                api->host().sendPacketTo(entry.second.getNetworkIdentifier(), packet);
        }
        return JS_UNDEFINED;
    }

    JSValue dimensionSpawnXp(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3f at;
        int32_t amount = 0;
        if (argc < 2 || !readPoint(ctx, argv[0], at) || JS_ToInt32(ctx, &amount, argv[1]) != 0)
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const JSValue refused = reachable(*api, level, at);
        if (JS_IsException(refused))
            return refused;
        api->host().spawnExperienceOrbs(level, at, amount);
        return JS_UNDEFINED;
    }

    // biomes: BiomeType carries the name without namespace; the registry knows the tags
    std::string biomeTypeId(const std::string &name) {
        return name.find(':') == std::string::npos ? "minecraft:" + name : name;
    }

    std::string biomeShortName(const std::string &id) {
        return id.compare(0, 10, "minecraft:") == 0 ? id.substr(10) : id;
    }

    JSValue makeBiomeType(ScriptApi &api, const std::string &name) {
        auto ref = std::make_unique<ScriptNamedRef>();
        ref->mName = biomeTypeId(name);
        return api.makeInstance("BiomeType", std::move(ref));
    }

    std::vector<std::string> biomeTags(ScriptApi &api, const std::string &id) {
        std::vector<std::string> tags;
        const BiomeRegistry &registry = api.host().getBiomes();
        const std::string name = biomeShortName(id);
        for (const BiomeDefinitionData &biome: registry.getBiomes()) {
            if (biome.mName != name && biome.mName != id)
                continue;
            if (biome.mTagIndexes.has_value()) {
                for (const uint16_t index: *biome.mTagIndexes) {
                    if (index < registry.getStrings().size())
                        tags.push_back(registry.getStrings()[index]);
                }
            }
            break;
        }
        return tags;
    }

    JSValue biomeGetId(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        return string(ctx, ScriptApi::fromContext(ctx)->native<ScriptNamedRef>(thisVal)->mName);
    }

    JSValue biomeGetTags(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &tag: biomeTags(*api, api->native<ScriptNamedRef>(thisVal)->mName))
            JS_SetPropertyUint32(ctx, array, index++, string(ctx, tag));
        return array;
    }

    JSValue biomeHasTags(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsArray(argv[0]))
            return typeError(ctx);
        const std::vector<std::string> tags = biomeTags(*api, api->native<ScriptNamedRef>(thisVal)->mName);
        uint32_t length = 0;
        JSValue lengthValue = JS_GetPropertyStr(ctx, argv[0], "length");
        JS_ToUint32(ctx, &length, lengthValue);
        JS_FreeValue(ctx, lengthValue);
        for (uint32_t i = 0; i < length; ++i) {
            JSValue entry = JS_GetPropertyUint32(ctx, argv[0], i);
            const std::string tag = toString(ctx, entry);
            JS_FreeValue(ctx, entry);
            if (std::find(tags.begin(), tags.end(), tag) == tags.end())
                return JS_FALSE;
        }
        return JS_TRUE;
    }

    // registered without being generated
    const char *const UNUSED_BIOMES[] = {
            "bamboo_jungle_hills", "birch_forest_hills", "birch_forest_hills_mutated", "cold_taiga_hills",
            "cold_taiga_mutated", "deep_warm_ocean", "desert_hills", "desert_mutated",
            "extreme_hills_edge", "extreme_hills_plus_trees_mutated", "forest_hills", "ice_mountains",
            "jungle_edge_mutated", "jungle_hills", "jungle_mutated", "mega_taiga_hills",
            "mesa_plateau", "mesa_plateau_mutated", "mesa_plateau_stone_mutated", "mushroom_island_shore",
            "redwood_taiga_hills_mutated", "roofed_forest_mutated", "savanna_plateau_mutated", "swampland_mutated",
            "taiga_hills", "taiga_mutated"};

    bool isUnusedBiome(const std::string &name) {
        return std::find(std::begin(UNUSED_BIOMES), std::end(UNUSED_BIOMES), biomeShortName(name))
               != std::end(UNUSED_BIOMES);
    }

    JSValue biomeTypesGet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsString(argv[0]))
            return typeError(ctx);
        BiomeChunkGenDataRegistry::initialize();
        const std::string name = toString(ctx, argv[0]);
        if (BiomeChunkGenDataRegistry::getBiomeId(name) < 0 && !isUnusedBiome(name))
            return JS_UNDEFINED;
        return makeBiomeType(*api, biomeShortName(biomeTypeId(name)));
    }

    JSValue biomeTypesGetAll(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        BiomeChunkGenDataRegistry::initialize();
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &name: BiomeChunkGenDataRegistry::getBiomeNames())
            JS_SetPropertyUint32(ctx, array, index++, makeBiomeType(*api, name));
        for (const char *name: UNUSED_BIOMES)
            JS_SetPropertyUint32(ctx, array, index++, makeBiomeType(*api, name));
        return array;
    }

    JSValue makeDimensionType(ScriptApi &api, const std::string &id) {
        auto ref = std::make_unique<ScriptNamedRef>();
        ref->mName = id;
        return api.makeInstance("DimensionType", std::move(ref));
    }

    JSValue dimensionTypeGetTypeId(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptNamedRef *ref = ScriptApi::fromContext(ctx)->native<ScriptNamedRef>(thisVal);
        return ref == nullptr ? JS_UNDEFINED : string(ctx, ref->mName);
    }

    // vanilla first, then custom dimensions in registration order
    std::vector<std::string> dimensionTypeIds() {
        std::vector<std::string> ids = {"minecraft:overworld", "minecraft:nether", "minecraft:the_end"};
        for (const auto &entry: Dimension::customDimensions())
            ids.push_back(entry.second);
        return ids;
    }

    JSValue dimensionTypesGet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1 || !JS_IsString(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        const std::string id = toString(ctx, argv[0]);
        for (const std::string &known: dimensionTypeIds()) {
            if (known == id)
                return makeDimensionType(*ScriptApi::fromContext(ctx), id);
        }
        return JS_UNDEFINED;
    }

    JSValue dimensionTypesGetAll(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &id: dimensionTypeIds())
            JS_SetPropertyUint32(ctx, array, index++, makeDimensionType(*api, id));
        return array;
    }

    std::string biomeNameById(int32_t id) {
        BiomeChunkGenDataRegistry::initialize();
        for (const std::string &name: BiomeChunkGenDataRegistry::getBiomeNames()) {
            if (BiomeChunkGenDataRegistry::getBiomeId(name) == id)
                return name;
        }
        return std::string();
    }

    JSValue dimensionGetBiome(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 1 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        if (!inWorld(level, at.y))
            return api->throwOutOfWorld(at);
        LevelChunk *chunk = level.peekChunkPtr(at.x >> 4, at.z >> 4);
        if (chunk == nullptr)
            return api->throwUnloadedChunk(at);
        const int32_t id = (int32_t) chunk->getBiomeAt(at.x & 15, std::min(at.y, level.getMaxY()), at.z & 15);
        const std::string name = biomeNameById(id);
        if (name.empty())
            return JS_UNDEFINED;
        return makeBiomeType(*api, name);
    }

    JSValue dimensionClosestBiome(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 2 || !readBlockLocation(ctx, argv[0], at))
            return typeError(ctx);
        std::string name;
        if (JS_IsString(argv[1])) {
            name = toString(ctx, argv[1]);
        } else if (const ScriptNamedRef *biome = api->native<ScriptNamedRef>(argv[1])) {
            name = biome->mName;
        } else {
            return typeError(ctx);
        }
        BiomeChunkGenDataRegistry::initialize();
        const int32_t id = BiomeChunkGenDataRegistry::getBiomeId(name);
        if (id < 0)
            return JS_UNDEFINED;
        // without boundingSize the box is 8000, 1024, 8000
        Vector3f size(8000.0f, 1024.0f, 8000.0f);
        if (argc >= 3 && JS_IsObject(argv[2])) {
            JSValue bounds = JS_GetPropertyStr(ctx, argv[2], "boundingSize");
            const bool given = !JS_IsUndefined(bounds);
            const bool valid = !given || readPoint(ctx, bounds, size);
            JS_FreeValue(ctx, bounds);
            if (!valid)
                return typeError(ctx);
        }
        const BiomeSearch::Result result = BiomeSearch::findInBox(levelOf(ctx, thisVal).getGenerator(), at, id, size);
        if (!result.mFound)
            return JS_UNDEFINED;
        return vector3(ctx, (float) result.mPosition.x, (float) result.mPosition.y, (float) result.mPosition.z);
    }

    std::vector<std::string> stringList(JSContext *ctx, JSValueConst object, const char *key) {
        std::vector<std::string> values;
        JSValue list = JS_IsObject(object) ? JS_GetPropertyStr(ctx, object, key) : JS_UNDEFINED;
        if (JS_IsArray(list)) {
            uint32_t length = 0;
            JSValue lengthValue = JS_GetPropertyStr(ctx, list, "length");
            JS_ToUint32(ctx, &length, lengthValue);
            JS_FreeValue(ctx, lengthValue);
            for (uint32_t index = 0; index < length; ++index) {
                JSValue entry = JS_GetPropertyUint32(ctx, list, index);
                values.push_back(toString(ctx, entry));
                JS_FreeValue(ctx, entry);
            }
        }
        JS_FreeValue(ctx, list);
        return values;
    }

    bool contains(const std::vector<std::string> &list, const std::string &value) {
        return std::find(list.begin(), list.end(), value) != list.end();
    }

    // the rule as the definitions word it: excluded biomes or tags fail at once; a superset needs one included
    // biome, else every biome must be included
    JSValue dimensionContainsBiomes(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 3 || !JS_IsObject(argv[0]) || !JS_IsObject(argv[1]))
            return typeError(ctx);
        Level &level = levelOf(ctx, thisVal);
        const bool superset = JS_ToBool(ctx, argv[2]) == 1;
        std::vector<Vector3i> locations;
        if (!api->readVolume(argv[0], locations))
            return JS_EXCEPTION;
        const std::vector<std::string> includeBiomes = stringList(ctx, argv[1], "includeBiomes");
        const std::vector<std::string> excludeBiomes = stringList(ctx, argv[1], "excludeBiomes");
        const std::vector<std::string> includeTags = stringList(ctx, argv[1], "includeTags");
        const std::vector<std::string> excludeTags = stringList(ctx, argv[1], "excludeTags");
        // the namespace lists are beta only: a listed namespace counts as a listed biome
        const std::vector<std::string> includeNamespaces =
                api->isBeta() ? stringList(ctx, argv[1], "includeNamespaces") : std::vector<std::string>();
        const std::vector<std::string> excludeNamespaces =
                api->isBeta() ? stringList(ctx, argv[1], "excludeNamespaces") : std::vector<std::string>();

        if (includeBiomes.empty() && excludeBiomes.empty() && includeTags.empty() && excludeTags.empty()
            && includeNamespaces.empty() && excludeNamespaces.empty())
            return api->throwError("InvalidArgumentError", "Invalid value passed to argument [1]. Value did not match "
                                                           "one of the supported values.");

        std::vector<std::string> biomes;
        for (const Vector3i &location: locations) {
            // only the part inside the world is searched
            if (!inHeight(level, location.y))
                continue;
            LevelChunk *chunk = level.peekChunkPtr(location.x >> 4, location.z >> 4);
            const int32_t id = chunk != nullptr
                                       ? (int32_t) chunk->getBiomeAt(location.x & 15, location.y, location.z & 15)
                                       : level.pickBiome(location.x, location.y, location.z);
            const std::string name = biomeTypeId(biomeNameById(id));
            if (!contains(biomes, name))
                biomes.push_back(name);
        }

        const auto named = [](const std::vector<std::string> &list, const std::string &id) {
            return contains(list, id) || contains(list, biomeShortName(id));
        };
        const auto spaceOf = [](const std::string &id) { return id.substr(0, id.find(':')); };
        bool anyIncluded = false, allIncluded = true;
        for (const std::string &biome: biomes) {
            const std::vector<std::string> tags = biomeTags(*api, biome);
            if (named(excludeBiomes, biome) || contains(excludeNamespaces, spaceOf(biome)))
                return JS_FALSE;
            for (const std::string &tag: excludeTags) {
                if (contains(tags, tag))
                    return JS_FALSE;
            }
            bool allTags = !includeTags.empty();
            for (const std::string &tag: includeTags)
                allTags = allTags && contains(tags, tag);
            const bool listed = named(includeBiomes, biome) || contains(includeNamespaces, spaceOf(biome));
            const bool anyListed = !includeBiomes.empty() || !includeNamespaces.empty();
            const bool included = superset ? (listed || allTags)
                                           : ((!anyListed || listed) && (includeTags.empty() || allTags));
            anyIncluded = anyIncluded || included;
            allIncluded = allIncluded && included;
        }
        if (biomes.empty())
            return JS_FALSE;
        return JS_NewBool(ctx, superset ? anyIncluded : allIncluded);
    }

    // features: GeneratorRoot writes the level, the tracking copy tells the clients
    class TrackingRoot final : public GeneratorRoot {
    public:
        explicit TrackingRoot(Level &level) : GeneratorRoot(level) {}

        void setBlockStateAt(int32_t x, int32_t y, int32_t z, const BlockState &state) override {
            GeneratorRoot::setBlockStateAt(x, y, z, state);
            mChanged.emplace_back(x, y, z);
        }

        std::vector<Vector3i> mChanged;
    };

    void broadcastChanged(ScriptApi &api, Level &level, const std::vector<Vector3i> &changed) {
        std::unordered_set<int64_t> seen;
        for (const Vector3i &position: changed) {
            if (!seen.insert(BlockActorStore::packPosition(position)).second)
                continue;
            BlockActionHandler::broadcastBlockUpdate(api.host(), level, position,
                                                     level.getBlockState(position.x, position.y, position.z));
        }
    }

    struct TreeFeature {
        const char *mName;
        TreeWoodType mType;
    };

    // features of the 26.60 strings that the sapling trees draw; their data-driven shapes are not loaded
    const TreeFeature TREE_FEATURES[] = {
            {"minecraft:select_oak_tree_feature", TreeWoodType::OAK},
            {"minecraft:birch_tree_feature", TreeWoodType::BIRCH},
            {"minecraft:select_spruce_tree_feature", TreeWoodType::SPRUCE},
            {"minecraft:select_jungle_tree_feature", TreeWoodType::JUNGLE},
            {"minecraft:savanna_tree_feature", TreeWoodType::ACACIA},
            {"minecraft:select_roofed_tree_feature", TreeWoodType::DARK_OAK},
            {"minecraft:cherry_tree_feature", TreeWoodType::CHERRY},
            {"minecraft:pale_oak_tree_feature", TreeWoodType::PALE_OAK},
    };

    JSValue dimensionPlaceFeature(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 2 || !JS_IsString(argv[0]) || !readBlockLocation(ctx, argv[1], at))
            return typeError(ctx);
        const bool shouldThrow = argc >= 3 && JS_ToBool(ctx, argv[2]) == 1;
        const std::string given = toString(ctx, argv[0]);
        const std::string name = given.find(':') == std::string::npos ? "minecraft:" + given : given;
        Level &level = levelOf(ctx, thisVal);
        if (!inHeight(level, at.y))
            return api->throwOutOfWorld(at);
        if (!loaded(level, at))
            return api->throwUnloadedChunk(at);

        const TreeFeature *tree = nullptr;
        for (const TreeFeature &candidate: TREE_FEATURES) {
            if (name == candidate.mName)
                tree = &candidate;
        }
        if (tree == nullptr)
            return api->throwError("InvalidArgumentError", "Invalid value passed to argument [0]. Feature name " + given + " cannot be found in the registry");

        TrackingRoot root(level);
        SimpleRandom random((int64_t) std::chrono::steady_clock::now().time_since_epoch().count());
        LegacyTreeObject::growTree(root, at.x, at.y, at.z, random, tree->mType, false);
        if (root.mChanged.empty()) {
            if (shouldThrow)
                return api->throwError("Error", "Feature " + name + " could not be placed.");
            return JS_FALSE;
        }
        const std::vector<Vector3i> changed = root.mChanged;
        root.applySubChunkUpdate();
        broadcastChanged(*api, level, changed);
        return JS_TRUE;
    }

    // the rule scatters over the chunk holding the location, as world generation runs it
    JSValue dimensionPlaceFeatureRule(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Vector3i at;
        if (argc < 2 || !JS_IsString(argv[0]) || !readBlockLocation(ctx, argv[1], at))
            return typeError(ctx);
        const std::string given = toString(ctx, argv[0]);
        const std::string name = given.find(':') == std::string::npos ? "minecraft:" + given : given;
        Level &level = levelOf(ctx, thisVal);
        LevelChunk *chunk = level.peekChunkPtr(at.x >> 4, at.z >> 4);
        if (chunk == nullptr)
            return api->throwUnloadedChunk(at);

        BiomeChunkGenDataRegistry::initialize();
        GenerateFeatureRegistry::initialize();
        IFeaturePtr feature;
        for (const std::string &biome: BiomeChunkGenDataRegistry::getBiomeNames()) {
            const std::vector<BiomeFeatureEntry> *entries = BiomeChunkGenDataRegistry::getConsolidatedFeatures(
                    BiomeChunkGenDataRegistry::getBiomeId(biome));
            if (entries == nullptr)
                continue;
            for (const BiomeFeatureEntry &entry: *entries) {
                if (entry.mIdentifier != name)
                    continue;
                feature = GenerateFeatureRegistry::get(entry.mIdentifier);
                if (feature == nullptr)
                    feature = GenerateFeatureRegistry::get(entry.mFeature);
                break;
            }
            if (feature != nullptr)
                break;
        }
        if (feature == nullptr)
            return api->throwError("InvalidArgumentError", "Invalid value passed to argument [0]. Feature rule " + given + " cannot be found");

        TrackingRoot root(level);
        ChunkGenerateContext context(level, *chunk);
        feature->setRoot(&root);
        feature->apply(context);
        feature->setRoot(nullptr);
        const std::vector<Vector3i> changed = root.mChanged;
        root.applySubChunkUpdate();
        broadcastChanged(*api, level, changed);
        return JS_NewBool(ctx, !changed.empty());
    }
}

bool ScriptApi::readVolume(JSValueConst volume, std::vector<Vector3i> &locations) {
    JSContext *ctx = mContext;
    locations.clear();
    if (!JS_IsObject(volume)) {
        JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return false;
    }
    JSAtom atom = JS_NewAtom(ctx, "getBlockLocationIterator");
    JSValue iterator = JS_Invoke(ctx, volume, atom, 0, nullptr);
    JS_FreeAtom(ctx, atom);
    if (JS_IsException(iterator))
        return false;
    JSAtom next = JS_NewAtom(ctx, "next");
    bool ok = true;
    while (true) {
        JSValue step = JS_Invoke(ctx, iterator, next, 0, nullptr);
        if (JS_IsException(step)) {
            ok = false;
            break;
        }
        JSValue done = JS_GetPropertyStr(ctx, step, "done");
        const bool finished = JS_ToBool(ctx, done) == 1;
        JS_FreeValue(ctx, done);
        if (finished) {
            JS_FreeValue(ctx, step);
            break;
        }
        JSValue value = JS_GetPropertyStr(ctx, step, "value");
        Vector3i location;
        if (readBlockLocation(ctx, value, location))
            locations.push_back(location);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, step);
    }
    JS_FreeAtom(ctx, next);
    JS_FreeValue(ctx, iterator);
    return ok;
}

JSValue ScriptApi::makeListVolume(const std::vector<Vector3i> &locations) {
    JSValue array = JS_NewArray(mContext);
    uint32_t index = 0;
    for (const Vector3i &location: locations)
        JS_SetPropertyUint32(mContext, array, index++,
                             vector3(mContext, (float) location.x, (float) location.y, (float) location.z));
    if (!JS_IsFunction(mContext, mListVolume))
        return array;
    JSValue volume = JS_CallConstructor(mContext, mListVolume, 1, &array);
    JS_FreeValue(mContext, array);
    return volume;
}

void ScriptApi::_bindDimensionSurface() {
    JSValue dimension = prototypeOf("Dimension");
    property(dimension, "Dimension", "heightRange", dimensionGetHeightRange);
    property(dimension, "Dimension", "localizationKey", dimensionGetLocalizationKey);
    method(dimension, "Dimension", "getBlockFromRay", dimensionGetBlockFromRay, 3);
    method(dimension, "Dimension", "getEntitiesFromRay", dimensionGetEntitiesFromRay, 3);
    methodMagic(dimension, "Dimension", "getBlockAbove", dimensionGetBlockVertical, 2, 0);
    methodMagic(dimension, "Dimension", "getBlockBelow", dimensionGetBlockVertical, 2, 1);
    methodMagic(dimension, "Dimension", "getLightLevel", dimensionLight, 1, 0);
    methodMagic(dimension, "Dimension", "getSkyLightLevel", dimensionLight, 1, 1);
    method(dimension, "Dimension", "getTopmostBlock", dimensionGetTopmostBlock, 2);
    method(dimension, "Dimension", "isChunkLoaded", dimensionIsChunkLoaded, 1);
    method(dimension, "Dimension", "getGeneratedStructures", dimensionGetGeneratedStructures, 1);
    method(dimension, "Dimension", "setBlockPermutation", dimensionSetBlockPermutation, 2);
    method(dimension, "Dimension", "getEntitiesAtBlockLocation", dimensionGetEntitiesAtBlockLocation, 1);
    method(dimension, "Dimension", "getBlocks", dimensionGetBlocks, 3);
    method(dimension, "Dimension", "containsBlock", dimensionContainsBlock, 3);
    method(dimension, "Dimension", "fillBlocks", dimensionFillBlocks, 3);
    method(dimension, "Dimension", "cloneBlocks", dimensionCloneBlocks, 5);
    method(dimension, "Dimension", "createExplosion", dimensionCreateExplosion, 3);
    method(dimension, "Dimension", "setWeather", dimensionSetWeather, 2);
    method(dimension, "Dimension", "spawnXp", dimensionSpawnXp, 2);
    method(dimension, "Dimension", "getWeather", dimensionGetWeather, 0);
    methodMagic(dimension, "Dimension", "stopSound", dimensionStopSound, 1, 0);
    methodMagic(dimension, "Dimension", "stopAllSounds", dimensionStopSound, 0, 1);
    method(dimension, "Dimension", "getBiome", dimensionGetBiome, 1);
    method(dimension, "Dimension", "containsBiomes", dimensionContainsBiomes, 3);
    method(dimension, "Dimension", "calculateClosestBiomeFromSeed", dimensionClosestBiome, 3);
    method(dimension, "Dimension", "placeFeature", dimensionPlaceFeature, 3);
    method(dimension, "Dimension", "placeFeatureRule", dimensionPlaceFeatureRule, 2);

    if (mSurface.has("BiomeType")) {
        JSValue biome = defineClass("BiomeType");
        property(biome, "BiomeType", "id", biomeGetId);
        method(biome, "BiomeType", "getTags", biomeGetTags, 0);
        method(biome, "BiomeType", "hasTags", biomeHasTags, 1);
    }
    if (mSurface.has("BiomeTypes")) {
        defineClass("BiomeTypes");
        JSValue types = constructorOf("BiomeTypes");
        method(types, "BiomeTypes", "static get", biomeTypesGet, 1);
        method(types, "BiomeTypes", "static getAll", biomeTypesGetAll, 0);
    }

    if (mSurface.has("DimensionType")) {
        JSValue type = defineClass("DimensionType");
        property(type, "DimensionType", "typeId", dimensionTypeGetTypeId);
    }
    if (mSurface.has("DimensionTypes")) {
        defineClass("DimensionTypes");
        JSValue types = constructorOf("DimensionTypes");
        method(types, "DimensionTypes", "static get", dimensionTypesGet, 1);
        method(types, "DimensionTypes", "static getAll", dimensionTypesGetAll, 0);
    }
    // the 1.x typings carry the vanilla ids as statics
    if (mSurface.has("MinecraftDimensionTypes")) {
        defineClass("MinecraftDimensionTypes");
        JSValue types = constructorOf("MinecraftDimensionTypes");
        for (const auto &entry:
             {std::make_pair("nether", "minecraft:nether"), std::make_pair("overworld", "minecraft:overworld"),
              std::make_pair("theEnd", "minecraft:the_end")}) {
            if (mSurface.has(std::string("MinecraftDimensionTypes.static ") + entry.first))
                JS_DefinePropertyValueStr(mContext, types, entry.first, string(mContext, entry.second),
                                          JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        }
    }
}

#include "Scripting/Binding/ScriptApi.h"
#include "Scripting/Binding/ScriptTickState.h"
#include "Scripting/Binding/ScriptVanillaBlocks.h"
#include "Scripting/Binding/ScriptActorActions.h"

#include <functional>

#include "World/Actor/ServerActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "Network/Handler/ItemActorHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Level/GameRules.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/ScriptMessagePacket.h"
#include "Scripting/ScriptEngine.h"
#include "Server/PropertiesSettings.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "Core/Event/EventBus.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <unistd.h>
#endif

using namespace ScriptValues;

#include <map>

namespace {
    JSValue systemRun(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int magic) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        JSValue callback = JS_DupValue(ctx, argv[0]);
        void *pointer = JS_VALUE_GET_PTR(callback);

        int64_t ticks = 1;
        if (magic != 0 && argc >= 2)
            JS_ToInt64(ctx, &ticks, argv[1]);

        uint32_t id;
        if (magic == 0)
            id = api->scheduler().run(pointer);
        else if (magic == 1)
            id = api->scheduler().runTimeout(pointer, ticks);
        else
            id = api->scheduler().runInterval(pointer, ticks);
        return JS_NewUint32(ctx, id);
    }

    JSValue systemClearRun(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        uint32_t id = 0;
        if (argc >= 1 && JS_ToUint32(ctx, &id, argv[0]) == 0)
            api->scheduler().clear(id);
        return JS_UNDEFINED;
    }

    JSValue systemGetCurrentTick(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_NewInt64(ctx, ScriptApi::fromContext(ctx)->host().getCurrentTick());
    }

    JSValue holderGetter(JSContext *ctx, JSValueConst, int, JSValueConst *, int magic) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        switch (magic) {
            case 0:
                return JS_DupValue(ctx, api->worldAfterEvents());
            case 1:
                return JS_DupValue(ctx, api->worldBeforeEvents());
            case 2:
                return JS_DupValue(ctx, api->systemAfterEvents());
            case 3:
                return JS_DupValue(ctx, api->systemBeforeEvents());
            case 4:
                return JS_DupValue(ctx, api->moduleScoreboard());
            case 6:
                return JS_DupValue(ctx, api->gameRules());
            case 7:
                return JS_DupValue(ctx, api->serverSystemInfo());
            default:
                return JS_DupValue(ctx, api->moduleTickingAreas());
        }
    }

    JSValue systemGetIsEditorWorld(JSContext *, JSValueConst, int, JSValueConst *) {
        return JS_FALSE;
    }

    // the server tier: total physical memory up to
    // 1.5, 2, 4 and 8 GiB, above is SuperHigh; the platform reads ullTotalPhys
    int32_t memoryTierOf(uint64_t bytes) {
        const uint64_t gib = 1024ull * 1024ull * 1024ull;
        if (bytes <= gib * 3 / 2)
            return 0;
        if (bytes <= gib * 2)
            return 1;
        if (bytes <= gib * 4)
            return 2;
        if (bytes <= gib * 8)
            return 3;
        return 4;
    }

    uint64_t physicalMemory() {
#if defined(_WIN32)
        MEMORYSTATUSEX status;
        status.dwLength = sizeof(status);
        return GlobalMemoryStatusEx(&status) ? (uint64_t) status.ullTotalPhys : 0;
#elif defined(__APPLE__)
        uint64_t bytes = 0;
        size_t size = sizeof(bytes);
        return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? bytes : 0;
#else
        const long pages = sysconf(_SC_PHYS_PAGES);
        const long pageSize = sysconf(_SC_PAGE_SIZE);
        return pages > 0 && pageSize > 0 ? (uint64_t) pages * (uint64_t) pageSize : 0;
#endif
    }

    // the server's own tier, or the client's on a ClientSystemInfo
    JSValue systemInfoGetMemoryTier(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (const ScriptPlayerPart *part = api->native<ScriptPlayerPart>(thisVal)) {
            ServerPlayer *player = api->resolvePlayerByHandle(part->mHandle);
            if (player == nullptr)
                return api->throwError("InvalidEntityError", "The player has left.");
            return JS_NewInt32(ctx, player->getClientDevice().mMemoryTier);
        }
        static const int32_t tier = memoryTierOf(physicalMemory());
        return JS_NewInt32(ctx, tier);
    }

    JSValue systemWaitTicks(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double ticks = 0.0;
        if (argc < 1 || !JS_IsNumber(argv[0]) || JS_ToFloat64(ctx, &ticks, argv[0]) != 0)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        if (!std::isfinite(ticks) || ticks < 1.0)
            return api->throwError("EngineError", "");

        JSValue resolvingFuncs[2];
        JSValue promise = JS_NewPromiseCapability(ctx, resolvingFuncs);
        JS_FreeValue(ctx, resolvingFuncs[1]);
        // the scheduler owns the resolver and calls it with no argument
        api->scheduler().runTimeout(JS_VALUE_GET_PTR(resolvingFuncs[0]), (int64_t) ticks);
        return promise;
    }

    JSValue systemSendScriptEvent(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsString(argv[1]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        const std::string id = toString(ctx, argv[0]);
        const size_t colon = id.find(':');
        const char *reason = nullptr;
        if (colon == std::string::npos || colon == 0 || colon + 1 >= id.size())
            reason = "NoNamespace";
        else if (id.compare(0, colon, "minecraft") == 0)
            reason = "DisallowedNamespace";
        if (reason != nullptr) {
            JSValue fields = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, fields, "reason", JS_NewString(ctx, reason));
            return api->throwError("NamespaceNameError", "", fields);
        }

        api->host().getScriptEngine().queueScriptEvent(id, toString(ctx, argv[1]));
        return JS_UNDEFINED;
    }

    World &defaultWorld(JSContext *ctx) {
        return ScriptApi::fromContext(ctx)->host().getWorlds().getDefault();
    }

    // official names; the server keys its rules in lowercase
    const char *const GAME_RULES[] = {"commandBlockOutput",
                                      "commandBlocksEnabled",
                                      "doDayLightCycle",
                                      "doEntityDrops",
                                      "doFireTick",
                                      "doImmediateRespawn",
                                      "doInsomnia",
                                      "doLimitedCrafting",
                                      "doMobLoot",
                                      "doMobSpawning",
                                      "doTileDrops",
                                      "doWeatherCycle",
                                      "drowningDamage",
                                      "fallDamage",
                                      "fireDamage",
                                      "freezeDamage",
                                      "functionCommandLimit",
                                      "keepInventory",
                                      "maxCommandChainLength",
                                      "mobGriefing",
                                      "naturalRegeneration",
                                      "playersSleepingPercentage",
                                      "projectilesCanBreakBlocks",
                                      "pvp",
                                      "randomTickSpeed",
                                      "recipesUnlock",
                                      "respawnBlocksExplode",
                                      "sendCommandFeedback",
                                      "showBorderEffect",
                                      "showCoordinates",
                                      "showDaysPlayed",
                                      "showDeathMessages",
                                      "showRecipeMessages",
                                      "showTags",
                                      "spawnRadius",
                                      "tntExplodes",
                                      "tntExplosionDropDecay"};

    std::string gameRuleKey(int magic) {
        std::string key = GAME_RULES[magic];
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char character) { return (char) std::tolower(character); });
        return key;
    }

    JSValue gameRulesGet(JSContext *ctx, JSValueConst, int, JSValueConst *, int magic) {
        const GameRules::Rule *rule = defaultWorld(ctx).getOverworld().getGameRules().find(gameRuleKey(magic));
        if (rule == nullptr)
            return JS_UNDEFINED;
        if (rule->mType == GameRuleData::Type::Bool)
            return JS_NewBool(ctx, rule->mBoolValue);
        return JS_NewInt32(ctx, rule->mIntValue);
    }

    JSValue gameRulesSet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int magic) {
        const std::string key = gameRuleKey(magic);
        const GameRules::Rule *rule = defaultWorld(ctx).getOverworld().getGameRules().find(key);
        if (rule == nullptr || argc < 1)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        std::string value;
        if (rule->mType == GameRuleData::Type::Bool) {
            if (!JS_IsBool(argv[0]))
                return JS_ThrowTypeError(ctx, "Native type conversion failed.");
            value = JS_ToBool(ctx, argv[0]) == 1 ? "true" : "false";
        } else {
            int32_t number = 0;
            if (!JS_IsNumber(argv[0]) || JS_ToInt32(ctx, &number, argv[0]) != 0)
                return JS_ThrowTypeError(ctx, "Native type conversion failed.");
            // a value out of the rule's range changes nothing
            const int32_t most = key == "functioncommandlimit" ? 10000
                                 : key == "randomtickspeed"    ? 4096
                                 : key == "spawnradius"        ? 128
                                                               : 0;
            if (most != 0 && (number < 0 || number > most))
                return JS_UNDEFINED;
            value = std::to_string(number);
        }
        ScriptApi::fromContext(ctx)->host().changeScriptGameRule(key, value);
        return JS_UNDEFINED;
    }

    // PlayerWaypointsMode in its registration order: Off is 0, Everyone 1
    JSValue gameRulesGetPlayerWaypoints(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        const GameRules::Rule *rule = defaultWorld(ctx).getOverworld().getGameRules().find("playerwaypoints");
        if (rule == nullptr)
            return JS_UNDEFINED;
        return string(ctx, rule->mIntValue == 0 ? "Off" : "Everyone");
    }

    JSValue gameRulesSetPlayerWaypoints(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        const std::string mode = argc >= 1 && JS_IsString(argv[0]) ? toString(ctx, argv[0]) : std::string();
        if (mode != "Off" && mode != "Everyone")
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ScriptApi::fromContext(ctx)->host().changeScriptGameRule("playerwaypoints", mode == "Off" ? "0" : "1");
        return JS_UNDEFINED;
    }

    JSValue worldGetAllowCheats(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_NewBool(ctx, ScriptApi::fromContext(ctx)->host().getProperties().getAllowCheats());
    }

    // the level's commands flag; the clients learn it from a set commands enabled packet
    JSValue worldSetAllowCheats(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1 || !JS_IsBool(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ScriptApi::fromContext(ctx)->host().setCommandsEnabled(JS_ToBool(ctx, argv[0]) == 1);
        return JS_UNDEFINED;
    }

    // the level's packet sender carries a script message packet to every client
    JSValue worldBroadcastClientMessage(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsString(argv[1]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ScriptMessagePacket packet;
        packet.mChannel = toString(ctx, argv[0]);
        packet.mMessage = toString(ctx, argv[1]);
        ServerNetworkHandler &host = ScriptApi::fromContext(ctx)->host();
        for (auto &entry: host.getPlayers()) {
            if (entry.second.isSpawned())
                host.sendPacketTo(entry.second.getNetworkIdentifier(), packet);
        }
        return JS_UNDEFINED;
    }

    JSValue worldGetIsHardcore(JSContext *, JSValueConst, int, JSValueConst *) {
        return JS_FALSE;
    }

    JSValue worldGetSeed(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return string(ctx, std::to_string(defaultWorld(ctx).getSeed()));
    }

    JSValue worldGetTime(JSContext *ctx, JSValueConst, int, JSValueConst *, int magic) {
        const Level &level = defaultWorld(ctx).getOverworld();
        switch (magic) {
            case 0:
                return JS_NewInt64(ctx, level.getTime());
            case 1:
                return JS_NewInt64(ctx, level.getDayTime());
            case 2:
                return JS_NewInt64(ctx, level.getTime() / Level::TICKS_PER_DAY);
            default:
                // MoonPhase counts from the full moon, one phase a day
                return JS_NewInt32(ctx, (int32_t) ((level.getTime() / Level::TICKS_PER_DAY) % 8));
        }
    }

    JSValue worldSetTime(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int magic) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double time = 0.0;
        // the tick count is an int64: a time it cannot hold fails the conversion
        if (argc < 1 || !JS_IsNumber(argv[0]) || JS_ToFloat64(ctx, &time, argv[0]) != 0 || !std::isfinite(time)
            || time < -9223372036854775808.0 || time >= 9223372036854775808.0)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        World &world = defaultWorld(ctx);
        Level &level = world.getOverworld();
        if (magic == 0) {
            level.setTime((int64_t) time);
        } else {
            if (time < 0.0 || time > (double) Level::TICKS_PER_DAY)
                return api->throwError("Error", "");
            // keeps the day count: only the time of day moves
            level.setTime(level.getTime() / Level::TICKS_PER_DAY * Level::TICKS_PER_DAY + (int64_t) time);
        }
        api->host().broadcastWorldTime(world);
        return JS_UNDEFINED;
    }

    JSValue worldGetDefaultSpawnLocation(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        const Vector3i spawn = defaultWorld(ctx).getOverworld().getSpawnPosition();
        return vector3(ctx, (float) spawn.x, (float) spawn.y, (float) spawn.z);
    }

    JSValue worldSetDefaultSpawnLocation(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        if (argc < 1 || !readVector3(ctx, argv[0], x, y, z))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        Level &level = defaultWorld(ctx).getOverworld();
        const Vector3i spawn((int32_t) std::floor(x), (int32_t) std::floor(y), (int32_t) std::floor(z));
        if (spawn.y < level.getMinY() || spawn.y > level.getMaxY())
            return api->throwOutOfWorld(spawn);
        api->host().changeWorldSpawn(level, spawn);
        return JS_UNDEFINED;
    }

    const char *const DIFFICULTIES[] = {"Peaceful", "Easy", "Normal", "Hard"};

    JSValue worldGetDifficulty(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        const int index = (int) ScriptApi::fromContext(ctx)->host().getProperties().getDifficulty();
        return JS_NewString(ctx, DIFFICULTIES[index >= 0 && index < 4 ? index : 1]);
    }

    JSValue worldSetDifficulty(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        const std::string name = argc >= 1 && JS_IsString(argv[0]) ? toString(ctx, argv[0]) : std::string();
        for (int i = 0; i < 4; ++i) {
            if (name == DIFFICULTIES[i]) {
                ScriptApi::fromContext(ctx)->host().changeDifficulty((Difficulty) i);
                return JS_UNDEFINED;
            }
        }
        return JS_ThrowTypeError(ctx, "Native type conversion failed.");
    }

    JSValue worldGetPlayers(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        return ScriptApi::fromContext(ctx)->queryEntities(argc >= 1 ? argv[0] : JS_UNDEFINED, nullptr, true);
    }

    JSValue worldSetDynamicProperties(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1 || !JS_IsObject(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        if (!dynamicPropertySetAll(ctx, ScriptApi::fromContext(ctx)->host().getWorldDynamicProperties(), argv[0]))
            return JS_EXCEPTION;
        return JS_UNDEFINED;
    }

    JSValue worldGetDynamicPropertyTotalByteCount(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_NewInt64(ctx,
                           dynamicPropertyByteCount(ScriptApi::fromContext(ctx)->host().getWorldDynamicProperties()));
    }

    JSValue worldGetPackSettings(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        const ScriptModuleVersion *server = api.modules().find("@minecraft/server");
        const bool includeArrays =
                api.isBeta() || (server != nullptr && server->mTrack == ScriptApiTrack::Stable2 && server->mMinor >= 10);
        JSValue settings = JS_NewObject(ctx);
        for (const PackSetting &setting: api.packSettings()) {
            if (setting.mType == PackSetting::Type::StringArray && !includeArrays)
                continue;
            JS_DefinePropertyValueStr(ctx, settings, setting.mName.c_str(), api.makePackSettingValue(setting),
                                      JS_PROP_C_W_E);
        }
        return settings;
    }

    // the 1.x World.playSound: every player hears it, whatever their dimension, and no
    // SoundInstance tracks it
    JSValue worldPlaySound(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        if (argc < 2 || !JS_IsString(argv[0]) || !readVector3(ctx, argv[1], x, y, z))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ScriptSoundOptions options;
        JSValue refused = api->readSoundOptions(argc >= 3 ? argv[2] : JS_UNDEFINED, options, false);
        if (JS_IsException(refused))
            return refused;

        PlaySoundPacket packet;
        packet.mSound = toString(ctx, argv[0]);
        packet.mPosition = Vector3f((float) x, (float) y, (float) z);
        packet.mVolume = (float) options.mVolume;
        packet.mPitch = (float) options.mPitch;
        packet.mLoopCount = options.mLoopCount;
        EventSignal<WorldEffectBeforeEvent> &worldSound = api->host().getEventBus().before().mWorldSound;
        if (worldSound.hasSubscribers()) {
            std::map<Level *, std::vector<NetworkIdentifier>> levels;
            for (auto &entry: api->host().getPlayers()) {
                if (entry.second.isSpawned())
                    levels[&api->host().getLevelFor(entry.second)].push_back(entry.first);
            }
            for (auto &[level, viewers]: levels) {
                WorldEffectBeforeEvent event(*level, packet.mPosition, packet, viewers);
                worldSound.emit(event);
                if (!event.isCancelled())
                    api->host().getNetworkHandler().sendToMany(viewers, packet, api->host().getCodecContext());
            }
            return JS_UNDEFINED;
        }
        for (auto &entry: api->host().getPlayers()) {
            if (entry.second.isSpawned())
                api->host().sendPacketTo(entry.first, packet);
        }
        return JS_UNDEFINED;
    }

    JSValue worldSendMessage(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1)
            return JS_UNDEFINED;

        bool isJson = false;
        const std::string message = messageToRawText(ctx, argv[0], isJson);
        for (auto &entry: api->host().getPlayers()) {
            if (!entry.second.isSpawned())
                continue;
            if (isJson)
                api->host().sendJsonMessage(entry.second, message);
            else
                entry.second.sendMessage(message);
        }
        return JS_UNDEFINED;
    }

    JSValue worldGetAllPlayers(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (auto &entry: api->host().getPlayers()) {
            if (entry.second.isSpawned())
                JS_SetPropertyUint32(ctx, array, index++, api->makePlayer(entry.second));
        }
        return array;
    }

    JSValue worldGetDimension(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        std::string identifier = toString(ctx, argv[0]);
        if (identifier.find(':') == std::string::npos)
            identifier = "minecraft:" + identifier;

        // a turned-off Nether or End reads as unknown
        World &world = api->host().getWorlds().getDefault();
        if (identifier == "minecraft:nether" && world.hasLevel(DimensionType::Nether))
            return api->makeDimension(api->host().getDimension(DimensionType::Nether));
        if (identifier == "minecraft:the_end" && world.hasLevel(DimensionType::TheEnd))
            return api->makeDimension(api->host().getDimension(DimensionType::TheEnd));
        if (identifier == "minecraft:overworld")
            return api->makeDimension(api->host().getDimension(DimensionType::Overworld));
        bool custom = false;
        const DimensionType dimension = Dimension::findCustom(identifier, custom);
        if (custom && api->host().getWorlds().getDefault().hasLevel(dimension))
            return api->makeDimension(api->host().getDimension(dimension));
        return JS_ThrowTypeError(ctx, "Unknown dimension %s", identifier.c_str());
    }

    JSValue worldGetDynamicProperty(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1)
            return JS_UNDEFINED;
        return dynamicPropertyGet(ctx, api->host().getWorldDynamicProperties(), toString(ctx, argv[0]));
    }

    JSValue worldSetDynamicProperty(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc >= 1)
            dynamicPropertySet(ctx, api->host().getWorldDynamicProperties(), toString(ctx, argv[0]),
                               argc >= 2 ? argv[1] : JS_UNDEFINED);
        return JS_UNDEFINED;
    }

    JSValue worldGetDynamicPropertyIds(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return dynamicPropertyIds(ctx, ScriptApi::fromContext(ctx)->host().getWorldDynamicProperties());
    }

    JSValue worldClearDynamicProperties(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi::fromContext(ctx)->host().getWorldDynamicProperties().clear();
        return JS_UNDEFINED;
    }

    JSValue worldGetEntity(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 1)
            return JS_UNDEFINED;

        const std::string idText = toString(ctx, argv[0]);
        char *end = nullptr;
        const int64_t uniqueId = (int64_t) strtoll(idText.c_str(), &end, 10);
        if (end == idText.c_str())
            return JS_UNDEFINED;

        for (auto &entry: api->host().getPlayers()) {
            if (entry.second.isSpawned() && entry.second.getUniqueId() == uniqueId)
                return api->makePlayer(entry.second);
        }
        // as the game does, any entity still loaded: a dying mob, a projectile or a dropped item too
        if (ServerActor *actor = api->host().getActor(uniqueId))
            return actor->isRemoved() ? JS_UNDEFINED : api->makeActor(*actor);
        if (ItemActor *item = api->host().getItemEntity(uniqueId))
            return api->makeEntity(*item);
        return JS_UNDEFINED;
    }

    ScriptBlockRef *blockOf(JSContext *ctx, JSValueConst thisVal) {
        return ScriptApi::fromContext(ctx)->native<ScriptBlockRef>(thisVal);
    }

    Level &blockLevel(JSContext *ctx, const ScriptBlockRef &block) {
        return ScriptApi::fromContext(ctx)->resolveLevel(block.mWorldId, block.mDimension);
    }

    std::string blockIdentifier(JSContext *ctx, const ScriptBlockRef &block) {
        Level &level = blockLevel(ctx, block);
        const std::string name = level.getBlockState(block.mX, block.mY, block.mZ).mName;
        // the place a piston pushes a block into holds a moving block until it lands
        if (name == BlockNames::AIR && PistonSystem::isMovingInto(level, Vector3i(block.mX, block.mY, block.mZ)))
            return BlockNames::MOVING_BLOCK;
        return name;
    }

    JSValue blockGetCoord(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *, int magic) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        return JS_NewInt32(ctx, magic == 0 ? block->mX : (magic == 1 ? block->mY : block->mZ));
    }

    JSValue blockGetTypeId(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        return string(ctx, blockIdentifier(ctx, *blockOf(ctx, thisVal)));
    }

    // BlockType lives in the data bootstrap: the object BlockTypes.get hands out
    JSValue blockGetType(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        for (const auto &entry: api->moduleExports("@minecraft/server")) {
            if (entry.first != "BlockTypes")
                continue;
            JSValue get = JS_GetPropertyStr(ctx, entry.second, "get");
            JSValue id = string(ctx, blockIdentifier(ctx, *blockOf(ctx, thisVal)));
            JSValue type = JS_Call(ctx, get, entry.second, 1, &id);
            JS_FreeValue(ctx, id);
            JS_FreeValue(ctx, get);
            return type;
        }
        return JS_UNDEFINED;
    }

    JSValue blockGetIsAir(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        return JS_NewBool(ctx, blockIdentifier(ctx, *blockOf(ctx, thisVal)) == BlockNames::AIR);
    }

    JSValue blockGetIsValid(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        return JS_NewBool(ctx, ScriptApi::fromContext(ctx)->host().getWorlds().find(block->mWorldId) != nullptr
                          && blockLevel(ctx, *block).peekBlockPtr(block->mX, block->mY, block->mZ) != nullptr);
    }

    JSValue blockGetLocation(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        return vector3(ctx, (float) block->mX, (float) block->mY, (float) block->mZ);
    }

    JSValue blockGetDimension(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        return ScriptApi::fromContext(ctx)->makeDimension(blockLevel(ctx, *blockOf(ctx, thisVal)));
    }

    JSValue blockCenter(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        return vector3(ctx, (float) block->mX + 0.5f, (float) block->mY + 0.5f, (float) block->mZ + 0.5f);
    }

    JSValue blockOffset(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv, int magic) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        int32_t steps = 1;
        if (argc >= 1 && !JS_IsUndefined(argv[0]))
            JS_ToInt32(ctx, &steps, argv[0]);

        int32_t x = block->mX, y = block->mY, z = block->mZ;
        switch (magic) {
            case 0:
                y += steps;
                break;
            case 1:
                y -= steps;
                break;
            case 2:
                z -= steps;
                break;
            case 3:
                z += steps;
                break;
            case 4:
                x += steps;
                break;
            case 5:
                x -= steps;
                break;
            default:
                break;
        }
        ScriptApi *api = ScriptApi::fromContext(ctx);
        Level &level = blockLevel(ctx, *block);
        if (y < level.getMinY() || y > level.getMaxY() + 1)
            return api->throwOutOfWorld(Vector3i(x, y, z));
        if (level.peekChunkPtr(x >> 4, z >> 4) == nullptr)
            return JS_UNDEFINED;
        return api->makeBlock(level, x, y, z);
    }

    std::string typeIdentifier(JSContext *ctx, JSValueConst value) {
        if (!JS_IsObject(value))
            return toString(ctx, value);

        JSValue typeValue = JS_GetPropertyStr(ctx, value, "type");
        JSValue idValue = JS_GetPropertyStr(ctx, JS_IsObject(typeValue) ? typeValue : value, "id");
        const std::string identifier = toString(ctx, idValue);
        JS_FreeValue(ctx, idValue);
        JS_FreeValue(ctx, typeValue);
        return identifier;
    }

    // a block written or an entity spawned by a script: in the world's height, in a loaded chunk (the game
    // throws instead of generating the column)
    JSValue writableAt(ScriptApi &api, Level &level, const Vector3i &position) {
        if (position.y < level.getMinY() || position.y > level.getMaxY() + 1)
            return api.throwOutOfWorld(position);
        if (level.peekChunkPtr(position.x >> 4, position.z >> 4) == nullptr)
            return api.throwUnloadedChunk(position);
        return JS_UNDEFINED;
    }

    // placing out of the world does nothing, without an error; false with the error when the chunk is not loaded
    bool placesAt(ScriptApi &api, Level &level, const Vector3i &position, JSValue &answer) {
        answer = JS_UNDEFINED;
        if (position.y < level.getMinY() || position.y > level.getMaxY())
            return false;
        if (level.peekChunkPtr(position.x >> 4, position.z >> 4) != nullptr)
            return true;
        answer = api.throwUnloadedChunk(position);
        return false;
    }

    bool inIntRange(double value) {
        return std::isfinite(value) && value >= (double) INT32_MIN && value < (double) INT32_MAX + 1.0;
    }

    bool readPosition(JSContext *ctx, JSValueConst value, double &x, double &y, double &z, Vector3i &block) {
        if (!readVector3(ctx, value, x, y, z) || !inIntRange(x) || !inIntRange(y) || !inIntRange(z))
            return false;
        block = Vector3i((int32_t) std::floor(x), (int32_t) std::floor(y), (int32_t) std::floor(z));
        return true;
    }

    JSValue blockSetType(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        if (argc < 1)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const std::string type = typeIdentifier(ctx, argv[0]);
        Level &level = blockLevel(ctx, *block);
        JSValue answer;
        if (!ScriptApi::isKnownBlock(ScriptVanillaBlocks::blockTypeOf(type)))
            return api->throwError("Error", "Block type " + type + " not found.");
        if (!placesAt(*api, level, Vector3i(block->mX, block->mY, block->mZ), answer))
            return answer;
        api->setBlockType(level, block->mX, block->mY, block->mZ, type);
        return JS_UNDEFINED;
    }

    JSValue blockSetPermutation(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        const ScriptBlockRef *block = blockOf(ctx, thisVal);
        if (argc < 1 || !JS_IsObject(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        ScriptApi *api = ScriptApi::fromContext(ctx);
        BlockState state;
        if (!api->readPermutation(argv[0], state))
            return JS_UNDEFINED;
        Level &level = blockLevel(ctx, *block);
        JSValue answer;
        if (!placesAt(*api, level, Vector3i(block->mX, block->mY, block->mZ), answer))
            return answer;
        api->setBlock(level, block->mX, block->mY, block->mZ, state);
        return JS_UNDEFINED;
    }

    JSValue dimensionGetId(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptDimensionRef *ref = ScriptApi::fromContext(ctx)->native<ScriptDimensionRef>(thisVal);
        const std::string *custom = Dimension::customName(ref->mDimension);
        if (custom != nullptr)
            return string(ctx, *custom);
        if (ref->mDimension == DimensionType::Nether)
            return JS_NewString(ctx, "minecraft:nether");
        if (ref->mDimension == DimensionType::TheEnd)
            return JS_NewString(ctx, "minecraft:the_end");
        return JS_NewString(ctx, "minecraft:overworld");
    }

    JSValue dimensionGetBlock(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        if (argc < 1 || !readVector3(ctx, argv[0], x, y, z))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        Level &level = api->levelOf(thisVal);
        const Vector3i position((int32_t) std::floor(x), (int32_t) std::floor(y), (int32_t) std::floor(z));
        if (position.y < level.getMinY() || position.y > level.getMaxY() + 1)
            return api->throwOutOfWorld(position);
        // an unloaded chunk answers undefined, the way the game does
        if (level.peekChunkPtr(position.x >> 4, position.z >> 4) == nullptr)
            return JS_UNDEFINED;
        return api->makeBlock(level, position.x, position.y, position.z);
    }

    JSValue dimensionSetBlockType(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        Vector3i position;
        if (argc < 2 || !readPosition(ctx, argv[0], x, y, z, position))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        const std::string type = typeIdentifier(ctx, argv[1]);
        Level &level = api->levelOf(thisVal);
        JSValue answer;
        if (!ScriptApi::isKnownBlock(ScriptVanillaBlocks::blockTypeOf(type)))
            return api->throwError("Error", "Block type " + type + " not found.");
        if (!placesAt(*api, level, position, answer))
            return answer;
        api->setBlockType(level, position.x, position.y, position.z, type);
        return JS_UNDEFINED;
    }

    JSValue dimensionRunCommand(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return api->runCommand(api->levelOf(thisVal), nullptr, argc >= 1 ? toString(ctx, argv[0]) : std::string());
    }

    JSValue dimensionGetPlayers(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return api->queryEntities(argc >= 1 ? argv[0] : JS_UNDEFINED, &api->levelOf(thisVal), true);
    }

    JSValue dimensionSpawnEntity(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        Vector3i position;
        if (argc < 2 || !readPosition(ctx, argv[1], x, y, z, position))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        std::string type = typeIdentifier(ctx, argv[0]);
        if (type.find(':') == std::string::npos)
            type = "minecraft:" + type;
        Level &level = api->levelOf(thisVal);
        JSValue refused = writableAt(*api, level, position);
        if (JS_IsException(refused))
            return refused;
        // a falling block, a painting or a leash knot has no definition: the game doesn't know it as an entity type here
        if (EntityDefinitions::find(type) == nullptr
            && CustomContentRegistry::getInstance().getActorDefinition(type) == nullptr)
            return api->throwError("InvalidArgumentError", "Invalid value passed to argument [0]. '" + type
                                                                   + "' is not a valid entity type.");
        ServerActor *actor = api->host().spawnActor(level, type, Vector3f((float) x, (float) y, (float) z));
        // the game's messages by failure: only the peaceful refusal and the fallback reach here
        if (actor == nullptr)
            return api->throwError("EntitySpawnError",
                                   api->host().getProperties().getDifficulty() == Difficulty::Peaceful
                                           ? "Attempting to spawn a hostile mob in a peaceful world."
                                           : "Could not spawn Entity");
        // the script sees the entity its spawn event made, a baby or an adult
        const int64_t uniqueId = actor->getUniqueId();
        if (auto *mob = dynamic_cast<MobActor *>(actor)) {
            ScriptTickState::rememberSpawned(api->host(), uniqueId);
            mob->startDefinition(api->host());
            actor = api->host().getActor(uniqueId);
            if (actor == nullptr)
                return api->throwError("EntitySpawnError", "Could not spawn Entity");
        }
        return api->makeActor(*actor);
    }

    JSValue dimensionSpawnItem(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptItemRef *item = argc >= 1 ? api->native<ScriptItemRef>(argv[0]) : nullptr;
        double x = 0.0, y = 0.0, z = 0.0;
        Vector3i position;
        if (item == nullptr || argc < 2 || !readPosition(ctx, argv[1], x, y, z, position))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        JSValue refused = writableAt(*api, api->levelOf(thisVal), position);
        if (JS_IsException(refused))
            return refused;

        ItemStack stack;
        if (!api->toItemStack(*item->mItem, stack))
            return JS_UNDEFINED;
        ScriptApi::clampToStackSize(stack);
        ItemActor *spawned = ItemActorHandler::dropItem(
                api->host(), api->levelOf(thisVal), Vector3f((float) x, (float) y, (float) z), stack,
                ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
        if (spawned == nullptr)
            return JS_UNDEFINED;
        ScriptTickState::rememberSpawned(api->host(), spawned->getUniqueId());
        return api->makeEntity(*spawned);
    }

    JSValue dimensionSpawnParticle(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        double x = 0.0, y = 0.0, z = 0.0;
        if (argc < 2 || !readVector3(ctx, argv[1], x, y, z))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        Level &level = api->levelOf(thisVal);
        JSValue refused = writableAt(*api, level, Vector3i((int32_t) std::floor(x), (int32_t) std::floor(y),
                                                           (int32_t) std::floor(z)));
        if (JS_IsException(refused))
            return refused;
        std::string molang;
        bool hasMolang = false;
        if (!api->readMolang(argc >= 3 ? argv[2] : JS_UNDEFINED, molang, hasMolang))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        api->host().spawnParticleEffect(api->levelOf(thisVal), toString(ctx, argv[0]),
                                        Vector3f((float) x, (float) y, (float) z), hasMolang ? &molang : nullptr,
                                        nullptr);
        return JS_UNDEFINED;
    }

    // the beta also takes an entity as the location: the sound follows it, and is never broadcast
    JSValue dimensionPlaySound(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptEntityRef *entity = argc >= 2 && api->isBeta() ? api->native<ScriptEntityRef>(argv[1]) : nullptr;
        double x = 0.0, y = 0.0, z = 0.0;
        if (argc < 2 || (entity == nullptr && !readVector3(ctx, argv[1], x, y, z)))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        ScriptSoundOptions options;
        JSValue refused = api->readSoundOptions(argc >= 3 ? argv[2] : JS_UNDEFINED, options, true);
        if (JS_IsException(refused))
            return refused;
        if (entity != nullptr) {
            if (options.mBroadcast)
                return api->throwError("Error",
                                       "Dimension::playSound: Broadcast sound currently cannot be attached to an "
                                       "entity.");
            Actor *actor = api->resolveEntity(*entity);
            if (actor == nullptr)
                return api->throwError("Error", "Dimension::playSound: Failed to get entity for sound location.");
            const Vector3f &at = actor->getPosition();
            x = at.x;
            y = at.y;
            z = at.z;
        }
        return api->playSound(api->levelOf(thisVal), nullptr, toString(ctx, argv[0]),
                              Vector3f((float) x, (float) y, (float) z), options, entity);
    }

    JSValue dimensionGetEntities(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return api->queryEntities(argc >= 1 ? argv[0] : JS_UNDEFINED, &api->levelOf(thisVal), false);
    }

    double readNumber(JSContext *ctx, JSValueConst object, const char *key, double fallback) {
        JSValue value = JS_GetPropertyStr(ctx, object, key);
        double result = fallback;
        if (!JS_IsUndefined(value))
            JS_ToFloat64(ctx, &result, value);
        JS_FreeValue(ctx, value);
        return result;
    }

}

namespace {
    World &worldOfPack(ScriptApi &api) {
        return api.host().getWorlds().getDefault();
    }

    const TickingArea *findArea(ScriptApi &api, const std::string &name) {
        const std::vector<std::string> &names = api.tickingAreaNames();
        if (std::find(names.begin(), names.end(), name) == names.end())
            return nullptr;
        for (const TickingArea &area: worldOfPack(api).getTickingAreas().getAreas()) {
            if (area.mName == name)
                return &area;
        }
        return nullptr;
    }

    std::string areaIdentifier(JSContext *ctx, JSValueConst value) {
        if (!JS_IsObject(value))
            return toString(ctx, value);
        JSValue identifier = JS_GetPropertyStr(ctx, value, "identifier");
        const std::string name = toString(ctx, identifier);
        JS_FreeValue(ctx, identifier);
        return name;
    }

    bool areaLoaded(ScriptApi &api, const TickingArea &area) {
        Level &level = worldOfPack(api).getLevel(area.mDimension);
        for (const int64_t column: area.getColumns()) {
            const int32_t chunkX = (int32_t) (column >> 32);
            const int32_t chunkZ = (int32_t) (uint32_t) column;
            if (level.peekBlockPtr(chunkX * 16, level.getMinY(), chunkZ * 16) == nullptr)
                return false;
        }
        return true;
    }

    JSValue makeTickingArea(ScriptApi &api, const TickingArea &area) {
        JSContext *ctx = api.context();
        Level &level = worldOfPack(api).getLevel(area.mDimension);
        const std::vector<int64_t> columns = area.getColumns();
        const bool loaded = areaLoaded(api, area);

        JSValue object = JS_NewObject(ctx);
        JSValue box = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, box, "min",
                          vector3(ctx, (float) area.mMinX, (float) level.getMinY(), (float) area.mMinZ));
        JS_SetPropertyStr(ctx, box, "max",
                          vector3(ctx, (float) area.mMaxX, (float) level.getMaxY(), (float) area.mMaxZ));
        JS_SetPropertyStr(ctx, object, "boundingBox", box);
        JS_SetPropertyStr(ctx, object, "chunkCount", JS_NewInt32(ctx, (int32_t) columns.size()));
        JS_SetPropertyStr(ctx, object, "dimension", api.makeDimension(level));
        JS_SetPropertyStr(ctx, object, "identifier", string(ctx, area.mName));
        JS_SetPropertyStr(ctx, object, "isFullyLoaded", JS_NewBool(ctx, loaded));
        return object;
    }

    JSValue tickingAreaError(ScriptApi &api, const char *reason) {
        JSValue fields = JS_NewObject(api.context());
        JS_SetPropertyStr(api.context(), fields, "reason", JS_NewString(api.context(), reason));
        return api.throwError("TickingAreaError", "", fields);
    }

    // TickingAreaOptions; false for a conversion failure
    bool readTickingArea(ScriptApi &api, JSValueConst options, TickingArea &area) {
        JSContext *ctx = api.context();
        JSValue dimension = JS_GetPropertyStr(ctx, options, "dimension");
        JSValue from = JS_GetPropertyStr(ctx, options, "from");
        JSValue to = JS_GetPropertyStr(ctx, options, "to");
        double fx = 0, fy = 0, fz = 0, tx = 0, ty = 0, tz = 0;
        const bool valid = api.native<ScriptDimensionRef>(dimension) != nullptr && readVector3(ctx, from, fx, fy, fz)
                           && readVector3(ctx, to, tx, ty, tz) && inIntRange(fx) && inIntRange(fy)
                           && inIntRange(fz) && inIntRange(tx) && inIntRange(ty) && inIntRange(tz);
        if (valid) {
            area = TickingArea::box(
                    Vector3i((int32_t) std::floor(fx), (int32_t) std::floor(fy), (int32_t) std::floor(fz)),
                    Vector3i((int32_t) std::floor(tx), (int32_t) std::floor(ty), (int32_t) std::floor(tz)));
            area.mDimension = api.levelOf(dimension).getDimensionType();
        }
        JS_FreeValue(ctx, dimension);
        JS_FreeValue(ctx, from);
        JS_FreeValue(ctx, to);
        return valid;
    }

    int64_t scriptChunkCount(ScriptApi &api) {
        int64_t count = 0;
        for (const std::string &name: api.tickingAreaNames()) {
            if (const TickingArea *area = findArea(api, name))
                count += area->getChunkCount();
        }
        return count;
    }

    // the TickingAreaErrorReason refusing the area, null when it fits
    const char *capacityError(ScriptApi &api, const TickingArea &area) {
        if (area.getSideChunks() > TickingAreaManager::MAX_SIDE_CHUNKS)
            return "SideLengthExceeded";
        if (scriptChunkCount(api) + area.getChunkCount() > TickingAreaManager::MAX_SCRIPT_CHUNKS)
            return "OverChunkLimit";
        return nullptr;
    }

    JSValue tickingCreate(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        if (argc < 2 || !JS_IsObject(argv[1]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        const std::string name = toString(ctx, argv[0]);
        TickingArea area;
        if (!readTickingArea(api, argv[1], area))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        if (findArea(api, name) != nullptr)
            return tickingAreaError(api, "IdentifierAlreadyExists");
        if (const char *refused = capacityError(api, area))
            return tickingAreaError(api, refused);

        area.mName = name;
        worldOfPack(api).getTickingAreas().add(worldOfPack(api), area);
        api.tickingAreaNames().push_back(name);

        // settles once every chunk of the area is loaded, checked each tick
        JSValue functions[2];
        JSValue promise = JS_NewPromiseCapability(ctx, functions);
        api.pendingTickingAreas().push_back({name, functions[0], functions[1]});
        api.resolveTickingAreas();
        return promise;
    }

    void removeAreas(ScriptApi &api, const std::function<bool(const std::string &)> &match) {
        std::vector<std::string> &names = api.tickingAreaNames();
        worldOfPack(api).getTickingAreas().remove(worldOfPack(api), [&](const TickingArea &area) {
            return std::find(names.begin(), names.end(), area.mName) != names.end() && match(area.mName);
        });
        names.erase(std::remove_if(names.begin(), names.end(), match), names.end());
    }

    JSValue tickingRemove(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        const std::string name = argc >= 1 ? areaIdentifier(ctx, argv[0]) : std::string();
        if (findArea(api, name) == nullptr)
            return tickingAreaError(api, "UnknownIdentifier");
        removeAreas(api, [&name](const std::string &candidate) { return candidate == name; });
        return JS_UNDEFINED;
    }

    JSValue tickingRemoveAll(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        removeAreas(*ScriptApi::fromContext(ctx), [](const std::string &) { return true; });
        return JS_UNDEFINED;
    }

    JSValue tickingGet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        const TickingArea *area = argc >= 1 ? findArea(api, areaIdentifier(ctx, argv[0])) : nullptr;
        return area == nullptr ? JS_UNDEFINED : makeTickingArea(api, *area);
    }

    JSValue tickingHas(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        return JS_NewBool(ctx, argc >= 1 && findArea(api, toString(ctx, argv[0])) != nullptr);
    }

    JSValue tickingGetAll(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &name: api.tickingAreaNames()) {
            const TickingArea *area = findArea(api, name);
            if (area != nullptr)
                JS_SetPropertyUint32(ctx, array, index++, makeTickingArea(api, *area));
        }
        return array;
    }

    JSValue tickingChunkCount(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_NewInt64(ctx, scriptChunkCount(*ScriptApi::fromContext(ctx)));
    }

    // the limit is an optional<int> the level gets at creation, -1 when unset
    JSValue tickingMaxChunkCount(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        return JS_NewInt64(ctx, TickingAreaManager::MAX_SCRIPT_CHUNKS);
    }

    JSValue tickingHasCapacity(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        if (argc < 1 || !JS_IsObject(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        TickingArea area;
        if (!readTickingArea(api, argv[0], area))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return JS_NewBool(ctx, capacityError(api, area) == nullptr);
    }
}

void ScriptApi::resolveTickingAreas() {
    for (size_t i = 0; i < mPendingTickingAreas.size();) {
        PendingTickingArea &pending = mPendingTickingAreas[i];
        const TickingArea *area = findArea(*this, pending.mName);
        // a removed area rejects: it will never load
        if (area != nullptr && !areaLoaded(*this, *area)) {
            ++i;
            continue;
        }
        JSValue settle = area != nullptr ? pending.mResolve : pending.mReject;
        JSValue result = JS_Call(mContext, settle, JS_UNDEFINED, 0, nullptr);
        JS_FreeValue(mContext, result);
        JS_FreeValue(mContext, pending.mResolve);
        JS_FreeValue(mContext, pending.mReject);
        mPendingTickingAreas.erase(mPendingTickingAreas.begin() + (std::ptrdiff_t) i);
    }
}

void ScriptApi::_bindTickingAreas() {
    JSValue manager = defineClass("TickingAreaManager");
    property(manager, "TickingAreaManager", "chunkCount", tickingChunkCount);
    property(manager, "TickingAreaManager", "maxChunkCount", tickingMaxChunkCount);
    method(manager, "TickingAreaManager", "createTickingArea", tickingCreate, 2);
    method(manager, "TickingAreaManager", "getAllTickingAreas", tickingGetAll, 0);
    method(manager, "TickingAreaManager", "getTickingArea", tickingGet, 1);
    method(manager, "TickingAreaManager", "hasCapacity", tickingHasCapacity, 1);
    method(manager, "TickingAreaManager", "hasTickingArea", tickingHas, 1);
    method(manager, "TickingAreaManager", "removeAllTickingAreas", tickingRemoveAll, 0);
    method(manager, "TickingAreaManager", "removeTickingArea", tickingRemove, 1);
    if (mSurface.has("TickingAreaManager"))
        mTickingAreas = makeInstance("TickingAreaManager", std::make_unique<ScriptNative>());
}

JSValue ScriptApi::queryEntities(JSValueConst options, const Level *level, bool playersOnly) {
    JSContext *ctx = mContext;
    const bool hasOptions = JS_IsObject(options);
    ScriptActorActions::Area area;
    if (hasOptions) {
        double x = 0.0, y = 0.0, z = 0.0;
        JSValue location = JS_GetPropertyStr(ctx, options, "location");
        if (readVector3(ctx, location, x, y, z))
            area.mCenter = Vector3f((float) x, (float) y, (float) z);
        JS_FreeValue(ctx, location);
        JSValue volume = JS_GetPropertyStr(ctx, options, "volume");
        area.mHasVolume = JS_IsObject(volume) && readVector3(ctx, volume, x, y, z);
        if (area.mHasVolume)
            area.mVolume = Vector3f((float) x, (float) y, (float) z);
        JS_FreeValue(ctx, volume);
        area.mMinDistance = readNumber(ctx, options, "minDistance", -1.0);
        area.mMaxDistance = readNumber(ctx, options, "maxDistance", -1.0);
        const double closest = readNumber(ctx, options, "closest", 0.0);
        const double farthest = readNumber(ctx, options, "farthest", 0.0);
        area.mClosest = closest >= 1.0 ? (size_t) closest : 0;
        area.mFarthest = farthest >= 1.0 ? (size_t) farthest : 0;
    }

    const auto matches = [&](Actor &candidate) {
        if (!hasOptions)
            return true;
        JSValue value = makeEntity(candidate);
        const bool keep = queryAccepts(candidate, value, options);
        JS_FreeValue(ctx, value);
        return keep;
    };
    const ScriptActorActions::Scope scope = playersOnly ? ScriptActorActions::Scope::PlayersOnly
                                                        : ScriptActorActions::Scope::EntitiesAndItems;
    const std::vector<Actor *> selected = ScriptActorActions::select(mHost, level, scope, area, matches);

    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < selected.size(); ++i)
        JS_SetPropertyUint32(ctx, array, (uint32_t) i, makeEntity(*selected[i]));
    return array;
}


void ScriptApi::_bindSystem() {
    JSValue system = defineClass("System");
    methodMagic(system, "System", "run", systemRun, 1, 0);
    methodMagic(system, "System", "runTimeout", systemRun, 2, 1);
    methodMagic(system, "System", "runInterval", systemRun, 2, 2);
    method(system, "System", "clearRun", systemClearRun, 1);
    property(system, "System", "currentTick", systemGetCurrentTick);
    propertyMagic(system, "System", "afterEvents", holderGetter, 2);
    propertyMagic(system, "System", "beforeEvents", holderGetter, 3);
    property(system, "System", "isEditorWorld", systemGetIsEditorWorld);
    propertyMagic(system, "System", "serverSystemInfo", holderGetter, 7);
    method(system, "System", "waitTicks", systemWaitTicks, 1);
    method(system, "System", "sendScriptEvent", systemSendScriptEvent, 2);

    if (mSurface.has("SystemInfo")) {
        JSValue info = defineClass("SystemInfo");
        property(info, "SystemInfo", "memoryTier", systemInfoGetMemoryTier);
        mSystemInfo = makeInstance("SystemInfo", std::make_unique<ScriptNative>());
    }

    mSystem = makeInstance("System", std::make_unique<ScriptNative>());
    if (mSurface.has("system"))
        mServerExports.emplace_back("system", JS_DupValue(mContext, mSystem));
}

void ScriptApi::_bindWorld() {
    JSValue world = defineClass("World");
    method(world, "World", "sendMessage", worldSendMessage, 1);
    method(world, "World", "playSound", worldPlaySound, 3);
    method(world, "World", "getAllPlayers", worldGetAllPlayers, 0);
    method(world, "World", "getDimension", worldGetDimension, 1);
    method(world, "World", "getEntity", worldGetEntity, 1);
    method(world, "World", "getDynamicProperty", worldGetDynamicProperty, 1);
    method(world, "World", "setDynamicProperty", worldSetDynamicProperty, 2);
    method(world, "World", "getDynamicPropertyIds", worldGetDynamicPropertyIds, 0);
    method(world, "World", "clearDynamicProperties", worldClearDynamicProperties, 0);
    propertyMagic(world, "World", "afterEvents", holderGetter, 0);
    propertyMagic(world, "World", "beforeEvents", holderGetter, 1);
    propertyMagic(world, "World", "scoreboard", holderGetter, 4);
    _bindTickingAreas();
    propertyMagic(world, "World", "tickingAreaManager", holderGetter, 5);
    propertyMagic(world, "World", "gameRules", holderGetter, 6);
    property(world, "World", "isHardcore", worldGetIsHardcore);
    property(world, "World", "allowCheats", worldGetAllowCheats, worldSetAllowCheats);
    method(world, "World", "broadcastClientMessage", worldBroadcastClientMessage, 2);
    property(world, "World", "seed", worldGetSeed);
    methodMagic(world, "World", "getAbsoluteTime", worldGetTime, 0, 0);
    methodMagic(world, "World", "getTimeOfDay", worldGetTime, 0, 1);
    methodMagic(world, "World", "getDay", worldGetTime, 0, 2);
    methodMagic(world, "World", "getMoonPhase", worldGetTime, 0, 3);
    methodMagic(world, "World", "setAbsoluteTime", worldSetTime, 1, 0);
    methodMagic(world, "World", "setTimeOfDay", worldSetTime, 1, 1);
    method(world, "World", "getDefaultSpawnLocation", worldGetDefaultSpawnLocation, 0);
    method(world, "World", "setDefaultSpawnLocation", worldSetDefaultSpawnLocation, 1);
    method(world, "World", "getDifficulty", worldGetDifficulty, 0);
    method(world, "World", "setDifficulty", worldSetDifficulty, 1);
    method(world, "World", "getPlayers", worldGetPlayers, 1);
    method(world, "World", "setDynamicProperties", worldSetDynamicProperties, 1);
    method(world, "World", "getDynamicPropertyTotalByteCount", worldGetDynamicPropertyTotalByteCount, 0);
    method(world, "World", "getPackSettings", worldGetPackSettings, 0);

    if (mSurface.has("GameRules")) {
        JSValue rules = defineClass("GameRules");
        for (int i = 0; i < (int) (sizeof(GAME_RULES) / sizeof(GAME_RULES[0])); ++i)
            propertyMagic(rules, "GameRules", GAME_RULES[i], gameRulesGet, i, gameRulesSet);
        property(rules, "GameRules", "playerWaypoints", gameRulesGetPlayerWaypoints, gameRulesSetPlayerWaypoints);
        mGameRules = makeInstance("GameRules", std::make_unique<ScriptNative>());
    }

    mWorld = makeInstance("World", std::make_unique<ScriptNative>());
    if (mSurface.has("world"))
        mServerExports.emplace_back("world", JS_DupValue(mContext, mWorld));
}

void ScriptApi::_bindBlock() {
    JSValue block = defineClass("Block");
    method(block, "Block", "setType", blockSetType, 1);
    method(block, "Block", "setPermutation", blockSetPermutation, 1);
    method(block, "Block", "center", blockCenter, 0);
    methodMagic(block, "Block", "above", blockOffset, 1, 0);
    methodMagic(block, "Block", "below", blockOffset, 1, 1);
    methodMagic(block, "Block", "north", blockOffset, 1, 2);
    methodMagic(block, "Block", "south", blockOffset, 1, 3);
    methodMagic(block, "Block", "east", blockOffset, 1, 4);
    methodMagic(block, "Block", "west", blockOffset, 1, 5);
    property(block, "Block", "location", blockGetLocation);
    property(block, "Block", "dimension", blockGetDimension);
    property(block, "Block", "isValid", blockGetIsValid);
    propertyMagic(block, "Block", "x", blockGetCoord, 0);
    propertyMagic(block, "Block", "y", blockGetCoord, 1);
    propertyMagic(block, "Block", "z", blockGetCoord, 2);
    property(block, "Block", "typeId", blockGetTypeId);
    property(block, "Block", "type", blockGetType);
    property(block, "Block", "isAir", blockGetIsAir);

    _bindBlockSurface();
}

void ScriptApi::_bindDimension() {
    JSValue dimension = defineClass("Dimension");
    property(dimension, "Dimension", "id", dimensionGetId);
    method(dimension, "Dimension", "getBlock", dimensionGetBlock, 1);
    method(dimension, "Dimension", "setBlockType", dimensionSetBlockType, 2);
    method(dimension, "Dimension", "runCommand", dimensionRunCommand, 1);
    method(dimension, "Dimension", "getPlayers", dimensionGetPlayers, 1);
    method(dimension, "Dimension", "spawnEntity", dimensionSpawnEntity, 3);
    method(dimension, "Dimension", "spawnItem", dimensionSpawnItem, 2);
    method(dimension, "Dimension", "spawnParticle", dimensionSpawnParticle, 3);
    method(dimension, "Dimension", "playSound", dimensionPlaySound, 3);
    method(dimension, "Dimension", "getEntities", dimensionGetEntities, 1);
    _bindDimensionSurface();
    _bindPoi();
}

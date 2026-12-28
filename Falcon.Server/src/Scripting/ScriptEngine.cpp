#include "Scripting/ScriptEngine.h"
#include "World/Inventory/VirtualContainer.h"

#include <algorithm>

#include "World/Actor/MobEffect.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileHitSystem.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Event/EventBus.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Binding/ScriptApi.h"
#include "Scripting/Binding/ScriptNatives.h"
#include "Scripting/Binding/ScriptNetBinding.h"
#include "Scripting/Binding/ScriptRayQueries.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "World/Actor/Misc/NpcSceneRegistry.h"
#include "World/Actor/Trade/TradeTableRegistry.h"
#include "Protocol/Packets/SyncWorldClocksPacket.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Server/ServerPaths.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace ScriptValues;

namespace {
    int64_t nowMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
    }

    const char *directionName(int32_t face) {
        static const char *NAMES[] = {"Down", "Up", "North", "South", "West", "East"};
        return face >= 0 && face < 6 ? NAMES[face] : "Up";
    }

    void fillBlockClick(ScriptApi &api, JSValue event, Level &level, const ItemUseTransaction &use) {
        JSContext *ctx = api.context();
        const Vector3i &position = use.mBlockPosition;
        const Vector3f &click = use.mClickPosition;
        JS_SetPropertyStr(ctx, event, "block", api.makeBlock(level, position.x, position.y, position.z));
        JS_SetPropertyStr(ctx, event, "blockFace", JS_NewString(ctx, directionName(use.mBlockFace)));
        JS_SetPropertyStr(ctx, event, "faceLocation", vector3(ctx, click.x, click.y, click.z));
    }

    bool isFirstBlockClick(const ItemUseTransaction &use) {
        return use.mTriggerType != ItemUseTriggerType::SimulationTick;
    }

    void fillItemUseOn(ScriptApi &api, JSValue event, ServerPlayer &player, Level &level,
                       const ItemUseTransaction &use, const ItemStack &item) {
        fillBlockClick(api, event, level, use);
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(item));
        if (api.surface().has("ItemUseOnAfterEvent.isFirstEvent"))
            JS_SetPropertyStr(ctx, event, "isFirstEvent", JS_NewBool(ctx, isFirstBlockClick(use)));
    }

    const CustomItemDefinition *heldCustomItem(ServerPlayer &player) {
        const ItemStack &held = player.getInventory().getItemInHand();
        if (held.isAir() || held.mDefinition == nullptr)
            return nullptr;
        return CustomContentRegistry::getInstance().findItem(held.mDefinition->getIdentifier());
    }

    // the states the block has where it stands, its defaults once it is gone or unloaded
    Tag statesAt(const CustomBlockDefinition &block, const Level &level, const Vector3i &position) {
        const BlockState *state = const_cast<Level &>(level).peekBlockPtr(position.x, position.y, position.z);
        if (state != nullptr && state->mName == block.mIdentifier)
            return state->mStates;
        return CustomContentRegistry::defaultStatesOf(block);
    }

    std::vector<CustomComponentUse> usesAt(const CustomBlockDefinition &block, const Level &level,
                                           const Vector3i &position) {
        return CustomContentRegistry::componentsFor(block, statesAt(block, level, position));
    }

    JSValue hitGetter(JSContext *ctx, JSValueConst, int, JSValueConst *, int, JSValue *data) {
        return JS_DupValue(ctx, data[0]);
    }

    void logLine(JSContext *ctx, int argc, JSValueConst *argv, bool warn) {
        std::ostringstream line;
        for (int i = 0; i < argc; ++i) {
            if (i != 0)
                line << ' ';
            line << toString(ctx, argv[i]);
        }

        const ScriptApi *api = ScriptApi::fromContext(ctx);
        const char *pack = api == nullptr ? "script" : api->packName().c_str();
        if (warn)
            LOG_WARN(LogAreaID::Script, "[%s] %s", pack, line.str().c_str());
        else
            LOG_INFO(LogAreaID::Script, "[%s] %s", pack, line.str().c_str());
    }

    JSValue consoleLog(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        logLine(ctx, argc, argv, false);
        return JS_UNDEFINED;
    }

    JSValue consoleWarn(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        logLine(ctx, argc, argv, true);
        return JS_UNDEFINED;
    }

    void logException(JSContext *ctx, const std::string &pack, const std::string &where) {
        JSValue exception = JS_GetException(ctx);
        LOG_ERROR(LogAreaID::Script, "[%s] Script error in %s: %s", pack.c_str(), where.c_str(),
                  toString(ctx, exception).c_str());

        JSValue stack = JS_GetPropertyStr(ctx, exception, "stack");
        if (JS_IsString(stack)) {
            const std::string trace = toString(ctx, stack);
            if (!trace.empty())
                LOG_ERROR(LogAreaID::Script, "%s", trace.c_str());
        }
        JS_FreeValue(ctx, stack);
        JS_FreeValue(ctx, exception);
    }

    // a rejected promise nobody handled, logged like the game's "Unhandled promise rejection" once the
    // microtasks ran (a handler attached in the meantime takes it back off the list)
    struct PendingRejection {
        JSContext *mContext;
        JSValue mPromise;
        JSValue mReason;
    };

    std::unordered_map<const void *, std::vector<PendingRejection>> &pendingRejections() {
        static std::unordered_map<const void *, std::vector<PendingRejection>> pending;
        return pending;
    }

    void trackRejection(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool handled, void *opaque) {
        std::vector<PendingRejection> &list = pendingRejections()[opaque];
        if (handled) {
            for (auto it = list.begin(); it != list.end(); ++it) {
                if (JS_VALUE_GET_PTR(it->mPromise) == JS_VALUE_GET_PTR(promise)) {
                    JS_FreeValue(it->mContext, it->mPromise);
                    JS_FreeValue(it->mContext, it->mReason);
                    list.erase(it);
                    return;
                }
            }
            return;
        }
        list.push_back(PendingRejection{ctx, JS_DupValue(ctx, promise), JS_DupValue(ctx, reason)});
    }

    // a reason that cannot be turned into a string (a Symbol, a throwing toString) gets the fallback, and the
    // exception the conversion raised is consumed so it never surfaces as an unrelated script error later
    std::string rejectionText(JSContext *ctx, JSValueConst value, const char *fallback) {
        const char *chars = JS_ToCString(ctx, value);
        if (chars == nullptr) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return fallback;
        }
        std::string result(chars);
        JS_FreeCString(ctx, chars);
        return result;
    }

    // log: false only frees them (engine teardown)
    void flushRejections(const void *engine, bool log) {
        auto found = pendingRejections().find(engine);
        if (found == pendingRejections().end())
            return;
        std::vector<PendingRejection> list = std::move(found->second);
        pendingRejections().erase(found);
        for (PendingRejection &entry: list) {
            if (log) {
                const ScriptApi *api = ScriptApi::fromContext(entry.mContext);
                const std::string pack = api == nullptr ? std::string("script") : api->packName();
                LOG_ERROR(LogAreaID::Script, "[%s] Unhandled promise rejection: %s", pack.c_str(),
                          rejectionText(entry.mContext, entry.mReason, "(reason cannot be shown)").c_str());
                if (JS_IsObject(entry.mReason)) {
                    // a throwing stack getter must not leave its exception behind either
                    JSValue stack = JS_GetPropertyStr(entry.mContext, entry.mReason, "stack");
                    if (JS_IsException(stack)) {
                        JS_FreeValue(entry.mContext, JS_GetException(entry.mContext));
                    } else if (JS_IsString(stack)) {
                        const std::string trace = rejectionText(entry.mContext, stack, "");
                        if (!trace.empty())
                            LOG_ERROR(LogAreaID::Script, "%s", trace.c_str());
                    }
                    JS_FreeValue(entry.mContext, stack);
                }
            }
            JS_FreeValue(entry.mContext, entry.mPromise);
            JS_FreeValue(entry.mContext, entry.mReason);
        }
    }

    // called only between ticks: a native call such as Entity.addEffect dispatches events and pumps jobs while the
    // caller's JavaScript is still on the stack, and that caller may still attach a handler once it resumes.
    // A job left queued (one threw and stopped the pump) may attach one too.
    void reportRejections(const void *engine, JSRuntime *runtime) {
        if (!JS_IsJobPending(runtime))
            flushRejections(engine, true);
    }

    // collapses "." and ".." and keeps a leading slash
    std::string canonicalPath(const std::string &path) {
        std::vector<std::string> segments;
        size_t start = 0;
        while (start <= path.size()) {
            size_t end = path.find('/', start);
            if (end == std::string::npos)
                end = path.size();

            const std::string segment = path.substr(start, end - start);
            if (segment == "..") {
                if (!segments.empty())
                    segments.pop_back();
            } else if (segment != "." && !segment.empty()) {
                segments.push_back(segment);
            }
            start = end + 1;
        }

        std::string result = !path.empty() && path[0] == '/' ? "/" : "";
        for (size_t i = 0; i < segments.size(); ++i) {
            if (i != 0)
                result += "/";
            result += segments[i];
        }
        return result;
    }

    std::string readFile(const std::string &path) {
        std::ifstream file(path.c_str(), std::ios::binary);
        if (!file.is_open())
            return std::string();

        std::ostringstream buffer;
        buffer << file.rdbuf();
        return buffer.str();
    }

    char *scriptModuleNormalize(JSContext *ctx, const char *baseName, const char *name, void *) {
        std::string normalized = name;
        if (!normalized.empty() && normalized[0] == '.') {
            const std::string base(baseName);
            const size_t slash = base.find_last_of('/');
            normalized = canonicalPath((slash == std::string::npos ? std::string() : base.substr(0, slash + 1))
                                       + normalized);
        }

        char *result = (char *) js_malloc(ctx, normalized.size() + 1);
        if (result == nullptr)
            return nullptr;
        std::memcpy(result, normalized.c_str(), normalized.size() + 1);
        return result;
    }

    // native modules a pack declares are already registered: anything else must be a file inside its pack
    JSModuleDef *scriptModuleLoader(JSContext *ctx, const char *moduleName, void *) {
        const ScriptApi *api = ScriptApi::fromContext(ctx);
        const std::string name(moduleName);

        if (name.compare(0, 11, "@minecraft/") == 0) {
            const ScriptModuleVersion *module = api->modules().find(name);
            if (module != nullptr && !module->mImplemented)
                JS_ThrowReferenceError(ctx, "could not load module '%s': not available on this server", moduleName);
            else
                JS_ThrowReferenceError(ctx, "could not load module '%s'", moduleName);
            return nullptr;
        }

        // canonical first: a prefix test on "<root>/../.." would pass. windows walks up through either
        // separator, so both count
        std::string slashed = name;
        std::replace(slashed.begin(), slashed.end(), '\\', '/');
        if (canonicalPath(slashed) != slashed) {
            JS_ThrowReferenceError(ctx, "could not load module '%s'", moduleName);
            return nullptr;
        }

        std::string path = name;
        if (path.size() < 3 || path.compare(path.size() - 3, 3, ".js") != 0)
            path += ".js";
        const std::string root = canonicalPath(api->packRoot()) + "/";
        std::string source;
        if (path.compare(0, root.size(), root) == 0)
            source = readFile(path);
        if (source.empty() && path != name && name.compare(0, root.size(), root) == 0)
            source = readFile(name);
        if (source.empty()) {
            JS_ThrowReferenceError(ctx, "could not load module '%s'", moduleName);
            return nullptr;
        }

        JSValue compiled = JS_Eval(ctx, source.c_str(), source.size(), moduleName,
                                   JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
            return nullptr;

        JSModuleDef *module = (JSModuleDef *) JS_VALUE_GET_PTR(compiled);
        JS_FreeValue(ctx, compiled);
        return module;
    }

    void finalizeNative(JSRuntime *, JSValueConst value) {
        delete (ScriptNative *) JS_GetOpaque(value, JS_GetClassID(value));
    }
}

int _scriptInterruptHandler(JSRuntime *, void *opaque) {
    ScriptEngine *engine = (ScriptEngine *) opaque;
    if (engine == nullptr || nowMs() <= engine->mExecutionDeadlineMs)
        return 0;

    engine->_noteHang();
    return 1;
}

ScriptEngine::ScriptEngine() : mRuntime(nullptr), mWatchdogMs(DEFAULT_WATCHDOG_MS), mExecutionDeadlineMs(0) {
    mRuntime = JS_NewRuntime();
    if (mRuntime == nullptr) {
        LOG_ERROR(LogAreaID::Script, "Failed to create the QuickJS runtime");
        return;
    }

    // behavior pack scripts are untrusted: cap heap and native stack; the watchdog only bounds run time
    JS_SetMemoryLimit(mRuntime, SCRIPT_MEMORY_LIMIT_BYTES);
    JS_SetMaxStackSize(mRuntime, SCRIPT_MAX_STACK_BYTES);

    JS_SetInterruptHandler(mRuntime, _scriptInterruptHandler, this);
    JS_SetHostPromiseRejectionTracker(mRuntime, trackRejection, this);
    JS_SetModuleLoaderFunc(mRuntime, scriptModuleNormalize, scriptModuleLoader, nullptr);

    JS_NewClassID(mRuntime, &mNativeClassId);
    JSClassDef nativeClass{};
    nativeClass.class_name = "Object";
    nativeClass.finalizer = finalizeNative;
    JS_NewClass(mRuntime, mNativeClassId, &nativeClass);
}

ScriptEngine::~ScriptEngine() {
    if (mHost != nullptr && mHost->isTransportReady())
        mHost->getNetworkHandler().setSendHook(nullptr);
    MobEffectManager::setAddFilter(nullptr);
    MobEffectManager::setAddListener(nullptr);
    Actor::setHealHooks(nullptr, nullptr);
    Actor::setHealthListener(nullptr);
    // the held promises go before their contexts
    flushRejections(this, false);

    for (std::unique_ptr<ScriptApi> &api: mApis) {
        JSContext *context = api->context();
        api.reset();
        JS_FreeContext(context);
    }
    mApis.clear();

    if (mRuntime != nullptr)
        JS_FreeRuntime(mRuntime);
}

void ScriptEngine::bindHost(ServerNetworkHandler &host) {
    if (mRuntime == nullptr || mHost != nullptr)
        return;

    mHost = &host;
    mGameTests.bindHost(host);
    mPackConfigs.load(ServerPaths::file("config"));
    MobEffectManager::setAddFilter(
            [this](Actor &actor, MobEffectInstance &effect) { return !beforeEffectAdd(actor, effect); });
    MobEffectManager::setAddListener(
            [this](Actor &actor, const MobEffectInstance &effect) { onEffectAdd(actor, effect); });
    Actor::setHealHooks(
            [this](Actor &actor, float &amount, HealCause cause) {
                return !_beforeHeal(actor, amount, (int32_t) cause);
            },
            [this](Actor &actor, float amount, HealCause cause) { _onHeal(actor, amount, (int32_t) cause); });
    Actor::setHealthListener(
            [this](Actor &actor, float oldValue, float newValue) { _onHealthChanged(actor, oldValue, newValue); });
    _bindClockListener();
}

void ScriptEngine::_bindClockListener() {
    WorldClockSystem::Listener listener;
    const auto fire = [this](const char *key, const char *signal, const WorldClock &clock,
                             const WorldClockMarker *marker, int32_t *newTime) {
        bool cancelled = false;
        for (std::unique_ptr<ScriptApi> &api: mApis) {
            if (!api->hasSubscribers(key))
                continue;
            _arm();
            JSContext *ctx = api->context();
            JSValue event = api->makeEvent(signal);
            JS_SetPropertyStr(ctx, event, "clock", api->makeClock(clock.mName));
            if (marker != nullptr)
                JS_SetPropertyStr(ctx, event, "timeMarker", api->makeTimeMarker(clock.mName, marker->mName));
            if (newTime != nullptr) {
                JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
                JS_SetPropertyStr(ctx, event, "newTime", JS_NewInt32(ctx, *newTime));
                // emit frees the event: keep it to read newTime back
                JS_DupValue(ctx, event);
            }
            cancelled = api->emitClockEvent(key, event, clock.mName, marker == nullptr ? std::string() : marker->mName)
                        || cancelled;
            if (newTime != nullptr) {
                JSValue value = JS_GetPropertyStr(ctx, event, "newTime");
                double ticks = 0.0;
                if (JS_ToFloat64(ctx, &ticks, value) == 0 && std::isfinite(ticks) && ticks >= 0.0 && ticks <= INT32_MAX)
                    *newTime = (int32_t) ticks;
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, event);
            }
            _pumpJobs();
        }
        return cancelled;
    };
    listener.mTimeMarker = [fire](const WorldClock &clock, const WorldClockMarker &marker) {
        fire("after.worldClockOnTimeMarker", "WorldAfterEvents.worldClockOnTimeMarker", clock, &marker, nullptr);
    };
    listener.mTimeModified = [fire](const WorldClock &clock) {
        fire("after.worldClockOnTimeModified", "WorldAfterEvents.worldClockOnTimeModified", clock, nullptr, nullptr);
    };
    listener.mPauseChanged = [fire](const WorldClock &clock, bool paused) {
        if (paused)
            fire("after.worldClockOnPaused", "WorldAfterEvents.worldClockOnPaused", clock, nullptr, nullptr);
        else
            fire("after.worldClockOnResumed", "WorldAfterEvents.worldClockOnResumed", clock, nullptr, nullptr);
    };
    listener.mRestart = [fire](const WorldClock &clock, int32_t &newTime) {
        return fire("before.worldClockOnRestart", "WorldBeforeEvents.worldClockOnRestart", clock, nullptr, &newTime);
    };
    listener.mStateChanged = [this](const WorldClock &clock) {
        SyncWorldClocksPacket packet;
        WorldClockSystem::writeState(clock, packet);
        _broadcastClocks(packet);
    };
    listener.mMarkerChanged = [this](const WorldClock &clock, const WorldClockMarker &marker, bool added) {
        SyncWorldClocksPacket packet;
        if (added) {
            packet.mType = SyncWorldClocksType::AddTimeMarker;
            packet.mAddClockId = WorldClockSystem::idOf(clock.mName);
            TimeMarkerData data;
            data.mId = WorldClockSystem::idOf(marker.mName);
            data.mName = marker.mName;
            data.mTime = marker.mTime;
            data.mHasPeriod = marker.mHasPeriod;
            data.mPeriod = marker.mPeriod;
            packet.mAddTimeMarkers.push_back(data);
        } else {
            packet.mType = SyncWorldClocksType::RemoveTimeMarker;
            packet.mRemoveClockId = WorldClockSystem::idOf(clock.mName);
            packet.mRemoveTimeMarkerIds.push_back(WorldClockSystem::idOf(marker.mName));
        }
        _broadcastClocks(packet);
    };
    mClocks.setListener(std::move(listener));
}

void ScriptEngine::reloadPackConfigs(ScriptApi &caller) {
    mPackConfigs.reload();
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        if (api.get() != &caller && api->modules().find("@minecraft/server-net") != nullptr)
            api->refreshNetConfig();
    }
    // a 1.x pack can reload config from its entry before it joins mApis
    if (caller.modules().find("@minecraft/server-net") != nullptr)
        caller.refreshNetConfig();
}

void ScriptEngine::_broadcastClocks(const SyncWorldClocksPacket &packet) {
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    for (auto &entry: mHost->getPlayers()) {
        if (entry.second.isSpawned())
            mHost->getNetworkHandler().send(entry.first, packet, mHost->getCodecContext());
    }
}

void ScriptEngine::saveWorldClocks() {
    if (mHost != nullptr)
        mHost->getWorlds().getDefault().getOverworld().saveSavedData(WorldClockSystem::STORAGE_KEY, mClocks.save(),
                                                                     false);
}

void ScriptEngine::sendWorldClocks(ServerPlayer &player) {
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    SyncWorldClocksPacket packet;
    mClocks.writeRegistry(packet);
    mHost->getNetworkHandler().send(player.getNetworkIdentifier(), packet, mHost->getCodecContext());
}

void ScriptEngine::broadcastAimAssist(const CameraAimAssistPresetsPacket &packet) {
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    for (auto &entry: mHost->getPlayers()) {
        if (entry.second.isSpawned())
            mHost->getNetworkHandler().send(entry.first, packet, mHost->getCodecContext());
    }
}

void ScriptEngine::sendAimAssist(ServerPlayer &player) {
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    mHost->getNetworkHandler().send(player.getNetworkIdentifier(), mAimAssist.makePacket(), mHost->getCodecContext());
}

void ScriptEngine::setGraphicsOverride(const GraphicsOverrideParameterPacket &packet, ServerPlayer *target) {
    if (target == nullptr) {
        const auto key = std::make_pair(packet.mBiomeIdentifier, packet.mParameterType);
        if (packet.mReset)
            mGraphicsOverrides.erase(key);
        else
            mGraphicsOverrides.insert_or_assign(key, packet);
    }
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    if (target != nullptr) {
        mHost->getNetworkHandler().send(target->getNetworkIdentifier(), packet, mHost->getCodecContext());
        return;
    }
    for (auto &entry: mHost->getPlayers()) {
        if (entry.second.isSpawned())
            mHost->getNetworkHandler().send(entry.first, packet, mHost->getCodecContext());
    }
}

void ScriptEngine::sendGraphicsOverrides(ServerPlayer &player) {
    if (mHost == nullptr || !mHost->isTransportReady() || mGraphicsOverrides.empty())
        return;
    // a packet callback can change the active overrides during the replay
    const auto overrides = mGraphicsOverrides;
    for (const auto &entry: overrides)
        mHost->getNetworkHandler().send(player.getNetworkIdentifier(), entry.second, mHost->getCodecContext());
}

void ScriptEngine::stopGameTest(ScriptApi &api, int32_t id) {
    _arm();
    api.gameTestStop(id);
}

void ScriptEngine::_arm() {
    _dispatchWatchdog();
    ++mArmSerial;
    mExecutionDeadlineMs = nowMs() + mWatchdogMs;
}

void ScriptEngine::_noteHang() {
    if (mDispatchingWatchdog || mHangSerial == mArmSerial || mApis.empty())
        return;
    mHangSerial = mArmSerial;

    // every pack's code is named under its own root; bootstrap frames carry no such name
    JSContext *ctx = mApis.front()->context();
    for (int level = 0;; ++level) {
        const JSAtom atom = JS_GetScriptOrModuleName(ctx, level);
        if (atom == JS_ATOM_NULL)
            return;
        const char *name = JS_AtomToCString(ctx, atom);
        JS_FreeAtom(ctx, atom);
        if (name == nullptr)
            return;
        const std::string file(name);
        JS_FreeCString(ctx, name);
        for (const std::unique_ptr<ScriptApi> &api: mApis) {
            const std::string root = api->packRoot() + "/";
            if (file.compare(0, root.size(), root) == 0) {
                mHungApi = api.get();
                return;
            }
        }
    }
}

void ScriptEngine::_dispatchWatchdog() {
    if (mHungApi == nullptr || mDispatchingWatchdog)
        return;
    const ScriptApi *hung = mHungApi;
    mHungApi = nullptr;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (api.get() != hung)
            continue;
        mDispatchingWatchdog = true;
        mExecutionDeadlineMs = nowMs() + mWatchdogMs;
        api->watchdogTerminate("Hang");
        _pumpJobs();
        mDispatchingWatchdog = false;
        return;
    }
}

void ScriptEngine::_installConsole(JSContext *context) {
    JSValue global = JS_GetGlobalObject(context);
    JSValue console = JS_NewObject(context);

    JS_SetPropertyStr(context, console, "log", JS_NewCFunction(context, consoleLog, "log", 1));
    JS_SetPropertyStr(context, console, "info", JS_NewCFunction(context, consoleLog, "info", 1));
    JS_SetPropertyStr(context, console, "warn", JS_NewCFunction(context, consoleWarn, "warn", 1));
    JS_SetPropertyStr(context, console, "error", JS_NewCFunction(context, consoleWarn, "error", 1));

    JS_SetPropertyStr(context, global, "console", console);
    JS_FreeValue(context, global);
}

size_t ScriptEngine::loadPacks(const std::vector<BehaviorPack> &packs) {
    size_t loaded = 0;
    // the game reads sound definitions from the end of the pack stack and keeps the first: the last pack wins
    for (auto pack = packs.rbegin(); pack != packs.rend(); ++pack)
        mSounds.addPack(pack->mPath);
    for (const BehaviorPack &pack: packs) {
        // structures, loot and trade tables and dialogue scenes come from every pack, scripted or not
        mStructures.addPack(pack.mPath);
        LootTableRegistry::getInstance().addPack(pack.mPath);
        TradeTableRegistry::getInstance().addPack(pack.mPath);
        NpcSceneRegistry::getInstance().addPack(pack.mPath);
        if (pack.hasScript() && _loadPack(pack))
            loaded++;
    }
    return loaded;
}

bool ScriptEngine::_loadPack(const BehaviorPack &pack) {
    if (mHost == nullptr)
        return false;

    ScriptModuleSet modules;
    std::string error;
    if (!resolveScriptModules(pack.mName, pack.mScriptModuleUuid, pack.mScriptModules, modules, error)) {
        LOG_ERROR(LogAreaID::Script, "%s", error.c_str());
        return false;
    }

    // the module permission filter of the plugin manager
    const ScriptPackConfig &config = mPackConfigs.get(pack.mScriptModuleUuid);
    for (const ScriptModuleVersion &module: modules.getModules()) {
        if (!config.allowsModule(module.mName)) {
            LOG_ERROR(LogAreaID::Script,
                      "Plugin [%s] - requesting dependency on module [%s] but it is not configured to use it.",
                      pack.mName.c_str(), module.mName.c_str());
            return false;
        }
    }

    for (const ScriptModuleVersion &module: modules.getModules()) {
        if (!module.mImplemented)
            LOG_WARN(LogAreaID::Script, "[%s] module [%s] is not available on this server: importing it fails",
                     pack.mName.c_str(), module.mName.c_str());
    }

    // the entry stays inside its pack, like the modules it imports
    std::string entryPath = pack.scriptPath();
    std::replace(entryPath.begin(), entryPath.end(), '\\', '/');
    const std::string packRoot = canonicalPath(pack.mPath) + "/";
    if (canonicalPath(entryPath).compare(0, packRoot.size(), packRoot) != 0) {
        LOG_ERROR(LogAreaID::Script, "Script entry of %s is outside its pack", pack.mName.c_str());
        return false;
    }

    const std::string source = readFile(pack.scriptPath());
    if (source.empty()) {
        LOG_ERROR(LogAreaID::Script, "Could not open script %s", pack.scriptPath().c_str());
        return false;
    }

    JSContext *context = JS_NewContext(mRuntime);
    if (context == nullptr) {
        LOG_ERROR(LogAreaID::Script, "Plugin [%s] - failed to create context.", pack.mName.c_str());
        return false;
    }
    _installConsole(context);

    std::unique_ptr<ScriptApi> api(
            new ScriptApi(context, *mHost, mPlayers, mNativeClassId, pack.mName, canonicalPath(pack.mPath), modules));
    api->setPackSettings(pack.mSettings);
    api->setScriptModuleUuid(pack.mScriptModuleUuid);
    api->setScriptModuleVersion(pack.mScriptModuleVersion);
    api->setPackUuid(pack.mUuid);
    _arm();
    api->install();

    // 2.0 starts every script in early execution; 1.x scripts run with the world already up
    if (!api->isStable1())
        api->setPrivilege(ScriptPrivilege::Early);

    const std::string entry = canonicalPath(pack.scriptPath());
    _arm();
    JSValue result = JS_Eval(context, source.c_str(), source.size(), entry.c_str(), JS_EVAL_TYPE_MODULE);
    const bool ok = !JS_IsException(result);
    if (!ok)
        logException(context, pack.mName, entry);
    JS_FreeValue(context, result);

    mApis.push_back(std::move(api));
    _pumpJobs();
    return ok;
}

void ScriptEngine::startup() {
    // before startup: packs register their clocks during it
    Tag saved;
    if (mHost != nullptr
        && mHost->getWorlds().getDefault().getOverworld().loadSavedData(WorldClockSystem::STORAGE_KEY, saved, false))
        mClocks.load(saved);
    if (mHost != nullptr) {
        Level &overworld = mHost->getWorlds().getDefault().getOverworld();
        WorldClockSystem::LevelTime time;
        time.mGet = [&overworld]() { return overworld.getTime(); };
        time.mSet = [&overworld](int64_t value) { overworld.setTime(value); };
        time.mSetPaused = [&overworld](bool paused) { overworld.setTimePaused(paused); };
        mClocks.bindOverworld(std::move(time));
    }

    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        api->startup();
        _pumpJobs();
    }
    createCustomDimensions();
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        api->worldLoad();
        _pumpJobs();
    }
}

void ScriptEngine::shutdown() {
    mGameTests.stopAll();
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        api->shutdown();
        _pumpJobs();
    }
    reportRejections(this, mRuntime);
}

void ScriptEngine::_pumpJobs() {
    JSContext *pending = nullptr;

    for (;;) {
        const int status = JS_ExecutePendingJob(mRuntime, &pending);
        if (status <= 0) {
            if (status < 0 && pending != nullptr) {
                const ScriptApi *api = ScriptApi::fromContext(pending);
                logException(pending, api == nullptr ? std::string("script") : api->packName(), "microtask");
            }
            break;
        }
    }
    _dispatchWatchdog();
}

template <typename Fill>
bool ScriptEngine::_emit(const char *key, const char *signal, bool cancellable, Fill fill) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers(key))
            continue;

        _arm();
        JSValue event = api->makeEvent(signal);
        fill(*api, event);
        if (cancellable)
            JS_SetPropertyStr(api->context(), event, "cancel", JS_FALSE);
        cancelled = api->emit(key, event) || cancelled;
        _pumpJobs();
    }
    return cancellable && cancelled;
}

bool ScriptEngine::onProjectileHit(ServerActor &projectile, Level &level, const ProjectileHit &hit,
                                   const Vector3f &motion, const std::function<bool()> &strike) {
    const char *key = hit.mBlock ? "after.projectileHitBlock" : "after.projectileHitEntity";
    if (!hasSubscribers(key))
        return strike();

    // impacts can consume the projectile or change its owner, so retain the handles before applying effects
    struct PendingEvents {
        std::vector<std::pair<ScriptApi *, JSValue>> mEvents;
        ~PendingEvents() {
            for (const auto &[api, event]: mEvents)
                JS_FreeValue(api->context(), event);
        }
    } pending;
    pending.mEvents.reserve(mApis.size());
    const float speed = std::hypot(motion.x, motion.y, motion.z);
    const Vector3f direction = speed > 0.0f ? Vector3f(motion.x / speed, motion.y / speed, motion.z / speed)
                                            : Vector3f();
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers(key))
            continue;

        JSContext *ctx = api->context();
        JSValue event = api->makeEvent(hit.mBlock ? "WorldAfterEvents.projectileHitBlock"
                                                  : "WorldAfterEvents.projectileHitEntity");
        pending.mEvents.emplace_back(api.get(), event);
        JS_SetPropertyStr(ctx, event, "projectile", api->makeActor(projectile));
        JS_SetPropertyStr(ctx, event, "dimension", api->makeDimension(level));
        JS_SetPropertyStr(ctx, event, "location", vector3(ctx, hit.mPosition.x, hit.mPosition.y, hit.mPosition.z));
        JS_SetPropertyStr(ctx, event, "hitVector", vector3(ctx, direction.x, direction.y, direction.z));

        Actor *source = nullptr;
        if (projectile.hasOwnerPlayer())
            source = api->resolvePlayerByHandle(projectile.getOwnerPlayerHandle());
        if (source == nullptr && projectile.getOwnerUniqueId() != -1)
            source = api->host().getEntity(projectile.getOwnerUniqueId());
        if (source != nullptr)
            JS_SetPropertyStr(ctx, event, "source", api->makeEntity(*source));

        JSValue info = JS_NewObject(ctx);
        const char *getter;
        if (hit.mBlock) {
            const BlockClipHit &clip = *hit.mBlock;
            const Vector3i &block = clip.mBlock;
            JS_SetPropertyStr(ctx, info, "block", api->makeBlock(level, block.x, block.y, block.z));
            JS_SetPropertyStr(ctx, info, "face", JS_NewString(ctx, directionName(clip.mFace)));
            JS_SetPropertyStr(ctx, info, "faceLocation",
                              vector3(ctx, clip.mPosition.x - (float) block.x, clip.mPosition.y - (float) block.y,
                                      clip.mPosition.z - (float) block.z));
            getter = "getBlockHit";
        } else {
            JS_SetPropertyStr(ctx, info, "entity", api->makeEntity(*hit.mTarget));
            getter = "getEntityHit";
        }
        JSValue method = JS_NewCFunctionData(ctx, hitGetter, 0, 0, 1, &info);
        JS_FreeValue(ctx, info);
        JS_DefinePropertyValueStr(ctx, method, "name", JS_NewString(ctx, getter), JS_PROP_CONFIGURABLE);
        JS_SetPropertyStr(ctx, event, getter, method);
    }

    const bool consumed = strike();
    for (auto &[api, event]: pending.mEvents) {
        _arm();
        api->emit(key, std::exchange(event, JS_UNDEFINED));
        _pumpJobs();
    }
    return consumed;
}


bool ScriptEngine::beforeItemUseOnBlock(ServerPlayer &player, Level &level, const ItemUseTransaction &use,
                                        const ItemStack &item) {
    if (item.isAir())
        return false;
    return _emit("before.itemUseOn", "WorldBeforeEvents.itemUseOn", true, [&](ScriptApi &api, JSValue event) {
        fillItemUseOn(api, event, player, level, use, item);
    });
}

void ScriptEngine::onItemUseOnBlock(ServerPlayer &player, Level &level, const ItemUseTransaction &use,
                                    const ItemStack &item) {
    if (item.isAir())
        return;
    _emit("after.itemUseOn", "WorldAfterEvents.itemUseOn", false, [&](ScriptApi &api, JSValue event) {
        fillItemUseOn(api, event, player, level, use, item);
    });
}

bool ScriptEngine::onCustomItemUseOnBlock(ServerPlayer &player, Level &level, const ItemUseTransaction &use,
                                          const ItemStack &used, const BlockState &clicked) {
    if (used.isAir() || used.mDefinition == nullptr)
        return false;
    const CustomItemDefinition *item = CustomContentRegistry::getInstance().findItem(used.mDefinition->getIdentifier());
    if (item == nullptr)
        return false;

    return _fireComponent(false, item->mCustomComponents, "onUseOn", "ItemComponentUseOnEvent",
                          [&](ScriptApi &api, JSValue event) {
                              fillBlockClick(api, event, level, use);
                              JSContext *ctx = api.context();
                              JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
                              JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(used));
                              JS_SetPropertyStr(ctx, event, "usedOnBlockPermutation", api.makePermutation(clicked));
                          });
}

void ScriptEngine::onEntityHitBlock(Actor &damagingEntity, const Vector3i &position, int32_t face) {
    _emit("after.entityHitBlock", "WorldAfterEvents.entityHitBlock", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "damagingEntity", api.makeEntity(damagingEntity));
        Level &level = api.host().getLevelFor(damagingEntity);
        JS_SetPropertyStr(ctx, event, "hitBlock", api.makeBlock(level, position.x, position.y, position.z));
        JS_SetPropertyStr(ctx, event, "blockFace", JS_NewString(ctx, directionName(face)));
        if (api.surface().has("EntityHitBlockAfterEvent.hitBlockPermutation"))
            JS_SetPropertyStr(ctx, event, "hitBlockPermutation",
                              api.makePermutation(level.getBlockState(position.x, position.y, position.z)));
    });
}

void ScriptEngine::onEntityHitEntity(Actor &damagingEntity, Actor &hitEntity) {
    _emit("after.entityHitEntity", "WorldAfterEvents.entityHitEntity", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "damagingEntity", api.makeEntity(damagingEntity));
        JS_SetPropertyStr(api.context(), event, "hitEntity", api.makeEntity(hitEntity));
    });
}

namespace {
    // ItemFilter.includeTypes by type id, ItemType or name; a missing filter matches
    bool itemPassesFilter(JSContext *ctx, JSValueConst itemFilter, const ItemStack &item) {
        JSValue types = JS_IsObject(itemFilter) ? JS_GetPropertyStr(ctx, itemFilter, "includeTypes") : JS_UNDEFINED;
        bool accepted = true;
        if (JS_IsArray(types) && item.mDefinition != nullptr) {
            uint32_t length = 0;
            JSValue lengthValue = JS_GetPropertyStr(ctx, types, "length");
            JS_ToUint32(ctx, &length, lengthValue);
            JS_FreeValue(ctx, lengthValue);
            bool found = false;
            for (uint32_t index = 0; index < length && !found; ++index) {
                JSValue type = JS_GetPropertyUint32(ctx, types, index);
                JSValue id = JS_IsObject(type) ? JS_GetPropertyStr(ctx, type, "id") : JS_DupValue(ctx, type);
                std::string name = toString(ctx, id);
                if (name.find(':') == std::string::npos)
                    name = "minecraft:" + name;
                found = name == item.mDefinition->getIdentifier();
                JS_FreeValue(ctx, id);
                JS_FreeValue(ctx, type);
            }
            accepted = found;
        }
        JS_FreeValue(ctx, types);
        return accepted;
    }

    // EntityItemPickupEventOptions and EntityItemDropEventOptions: entityFilter on the entity, itemFilter on the item
    bool acceptsEntityItem(JSContext *ctx, JSValueConst options, JSValueConst entity, const ItemStack &item) {
        JSValue entityFilter = JS_GetPropertyStr(ctx, options, "entityFilter");
        bool accepted = ScriptApi::entityMatches(ctx, entity, entityFilter);
        JS_FreeValue(ctx, entityFilter);
        JSValue itemFilter = JS_GetPropertyStr(ctx, options, "itemFilter");
        accepted = accepted && itemPassesFilter(ctx, itemFilter, item);
        JS_FreeValue(ctx, itemFilter);
        return accepted;
    }
}

void ScriptEngine::onEntityItemDrop(Actor &entity, ItemActor &dropped) {
    const uint64_t runtimeId = dropped.getRuntimeId();
    const ItemStack item = dropped.getItem();
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("after.entityItemDrop"))
            continue;
        ItemActor *current = mHost->getItemEntityByRuntimeId(runtimeId);
        if (current == nullptr)
            break;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldAfterEvents.entityItemDrop");
        JSValue dropper = api->makeEntity(entity);
        JS_SetPropertyStr(ctx, event, "entity", JS_DupValue(ctx, dropper));
        JSValue items = JS_NewArray(ctx);
        JS_SetPropertyUint32(ctx, items, 0, api->makeEntity(*current));
        JS_SetPropertyStr(ctx, event, "items", items);
        api->emitFiltered("after.entityItemDrop", event,
                          [&](JSValueConst options) { return acceptsEntityItem(ctx, options, dropper, item); });
        JS_FreeValue(ctx, dropper);
        _pumpJobs();
    }
}

void ScriptEngine::onPlayerInteractWithBlock(ServerPlayer &player, Level &level, const ItemUseTransaction &use,
                                             const ItemStack &before, const ItemStack &after) {
    _emit("after.playerInteractWithBlock", "WorldAfterEvents.playerInteractWithBlock", false,
          [&](ScriptApi &api, JSValue event) {
              fillBlockClick(api, event, level, use);
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
              JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(after));
              JS_SetPropertyStr(ctx, event, "beforeItemStack", api.makeItem(before));
              JS_SetPropertyStr(ctx, event, "isFirstEvent", JS_NewBool(ctx, isFirstBlockClick(use)));
          });
}

bool ScriptEngine::onCustomBlockUse(ServerPlayer &player, const std::string &blockId, const Vector3i &position,
                                    int32_t face, const Vector3f &clickPosition) {
    if (mHost == nullptr || mApis.empty())
        return false;
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    if (block == nullptr)
        return false;

    Level &level = mHost->getLevelFor(player);
    return _fireComponent(true, usesAt(*block, level, position), "onPlayerInteract", "BlockComponentPlayerInteractEvent",
                          [&](ScriptApi &api, JSValue event) {
                              JSContext *ctx = api.context();
                              api.fillBlockEvent(event, level, position);
                              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
                              JS_SetPropertyStr(ctx, event, "face", JS_NewString(ctx, directionName(face)));
                              JS_SetPropertyStr(ctx, event, "faceLocation",
                                                vector3(ctx, clickPosition.x, clickPosition.y, clickPosition.z));
                          });
}

template <typename Fill, typename Read>
bool ScriptEngine::_fireComponent(bool blocks, const std::vector<CustomComponentUse> &uses, const char *hook,
                                   const char *eventClass, Fill fill, Read read) {
    if (uses.empty())
        return false;

    bool fired = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->handlesHook(blocks, uses, hook))
            continue;

        _arm();
        JSValue event = api->makeComponentEvent(eventClass);
        if (JS_IsUndefined(event))
            continue;
        fill(*api, event);
        api->fireComponents(blocks, uses, hook, event);
        fired = true;
        read(*api, event);
        JS_FreeValue(api->context(), event);
        _pumpJobs();
    }
    return fired;
}

template <typename Fill>
bool ScriptEngine::_fireComponent(bool blocks, const std::vector<CustomComponentUse> &uses, const char *hook,
                                   const char *eventClass, Fill fill) {
    return _fireComponent(blocks, uses, hook, eventClass, fill, [](ScriptApi &, JSValue) {});
}

bool ScriptEngine::isDimensionPending(const std::string &name) const {
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        const std::vector<std::string> &pending = api->pendingDimensions();
        if (std::find(pending.begin(), pending.end(), name) != pending.end())
            return true;
    }
    return false;
}

void ScriptEngine::createCustomDimensions() {
    if (mHost == nullptr)
        return;

    // DimensionNameIdTable keeps each custom name's id across restarts
    Level &overworld = mHost->getWorlds().getDefault().getOverworld();
    Tag table;
    if (!overworld.loadSavedData("DimensionNameIdTable", table, false))
        table = Tag::ofCompound();

    bool added = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        for (const std::string &name: api->pendingDimensions()) {
            const Tag *saved = table.get(name);
            const DimensionType dimension = Dimension::registerCustom(name, saved == nullptr ? -1 : saved->asInt());
            if (saved == nullptr || saved->asInt() != Dimension::toId(dimension)) {
                table.putInt(name, Dimension::toId(dimension));
                added = true;
            }
            for (World *world: mHost->getWorlds().getWorlds())
                world->addCustomLevel(dimension);
        }
    }
    if (added)
        overworld.saveSavedData("DimensionNameIdTable", table, false);
}

bool ScriptEngine::isCustomComponentRegistered(bool blocks, const std::string &name) const {
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        if (api->hasCustomComponent(blocks, name))
            return true;
    }
    return false;
}

const std::vector<std::string> *ScriptEngine::findCommandEnum(const std::string &name) const {
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        const std::vector<std::string> *values = api->findCommandEnum(name);
        if (values != nullptr)
            return values;
    }
    return nullptr;
}

void ScriptEngine::runGuarded(const std::function<void()> &call) {
    if (mGuardDepth++ == 0)
        _arm();
    call();
    if (--mGuardDepth == 0)
        _pumpJobs();
}

void ScriptEngine::_scheduleBlockTick(Level &level, const std::string &blockId, const Vector3i &position) {
    const CustomBlockDefinition *definition = CustomContentRegistry::getInstance().findBlock(blockId);
    if (definition == nullptr || !definition->mHasTick)
        return;

    std::uniform_int_distribution<int32_t> delay(definition->mTickMin, definition->mTickMax);
    level.scheduleBlockUpdate(position, delay(mTickRandom));
}

void ScriptEngine::onCustomBlockTick(Level &level, const std::string &blockId, const Vector3i &position) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    if (block == nullptr)
        return;

    // the game warns and skips onTick for a block without minecraft:tick
    if (block->mHasTick)
        _fireComponent(true, usesAt(*block, level, position), "onTick", "BlockComponentTickEvent",
                       [&](ScriptApi &api, JSValue event) { api.fillBlockEvent(event, level, position); });

    if (block->mTickLooping)
        _scheduleBlockTick(level, blockId, position);
}

void ScriptEngine::onCustomBlockRandomTick(Level &level, const std::string &blockId, const Vector3i &position) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    if (block == nullptr)
        return;

    _fireComponent(true, usesAt(*block, level, position), "onRandomTick", "BlockComponentRandomTickEvent",
                   [&](ScriptApi &api, JSValue event) { api.fillBlockEvent(event, level, position); });
}

// every pack's onNamedTick sees the event; isMine answers only for the one that scheduled it
void ScriptEngine::onCustomBlockNamedTick(Level &level, const Vector3i &position, const BlockState &state,
                                          const std::string &eventNamespace, const std::string &eventName) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(state.mName);
    if (block == nullptr)
        return;

    const std::vector<CustomComponentUse> uses = CustomContentRegistry::componentsFor(*block, state.mStates);
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->surface().has("BlockComponentNamedTickEvent") || !api->handlesHook(true, uses, "onNamedTick"))
            continue;

        _arm();
        auto data = std::make_unique<ScriptNamedTickEvent>();
        data->mNamespace = eventNamespace;
        data->mEventName = eventName;
        JSValue event = api->makeInstance("BlockComponentNamedTickEvent", std::move(data));
        api->fillBlockEvent(event, level, position);
        api->fireComponents(true, uses, "onNamedTick", event);
        JS_FreeValue(api->context(), event);
        _pumpJobs();
    }
}

void ScriptEngine::onCustomBlockNeighborChanged(Level &level, const Vector3i &position, const BlockState &state,
                                                const std::vector<NeighborChangeQueue::Change> &changes) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(state.mName);
    if (block == nullptr)
        return;

    const std::vector<CustomComponentUse> uses = CustomContentRegistry::componentsFor(*block, state.mStates);
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->surface().has("BlockComponentNeighborChangedAfterEvent")
            || !api->handlesHook(true, uses, "onNeighborChanged"))
            continue;

        _arm();
        auto data = std::make_unique<ScriptNeighborChangedEvent>();
        data->mChanges = changes;
        JSValue event = api->makeInstance("BlockComponentNeighborChangedAfterEvent", std::move(data));
        api->fillBlockEvent(event, level, position);
        api->fireComponents(true, uses, "onNeighborChanged", event);
        JS_FreeValue(api->context(), event);
        _pumpJobs();
    }
}

void ScriptEngine::onCustomBlockStep(Actor &actor, const Level &level, const std::string &blockId,
                                     const Vector3i &position) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        api->emitBlockStep(actor, level, block, position);
        _pumpJobs();
    }
}

void ScriptEngine::onCustomBlockStepOff(Actor &actor, const Level &level) {
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSteppingActors())
            continue;
        _arm();
        api->emitBlockStep(actor, level, nullptr, Vector3i());
        _pumpJobs();
    }
}

void ScriptEngine::onCustomBlockFallOn(Actor &actor, Level &level, const std::string &blockId, const Vector3i &position,
                                       float fallDistance) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    if (block == nullptr || !block->mEntityFallOn || fallDistance < block->mMinFallDistance)
        return;

    _fireComponent(true, usesAt(*block, level, position), "onEntityFallOn", "BlockComponentEntityFallOnEvent",
                   [&](ScriptApi &api, JSValue event) {
                       api.fillBlockEvent(event, level, position);
                       JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(actor));
                       JS_SetPropertyStr(api.context(), event, "fallDistance",
                                         JS_NewFloat64(api.context(), fallDistance));
                   });
}

void ScriptEngine::forgetLevel(const Level &level) {
    mRedstonePower.erase(&level);
    mGameTests.forgetLevel(level);
}

void ScriptEngine::onCustomBlockRedstone(Level &level, const std::string &blockId, const Vector3i &position,
                                         int32_t power) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(blockId);
    if (block == nullptr || !block->mRedstoneConsumer)
        return;

    std::unordered_map<int64_t, int32_t> &powers = mRedstonePower[&level];
    const int64_t key = RedstoneSystem::packPosition(position);
    const auto known = powers.find(key);
    const bool first = known == powers.end();
    const int32_t previous = first ? 0 : known->second;
    if (!first && previous == power)
        return;
    powers[key] = power;

    if (power < block->mRedstoneMinPower || (first && power == 0))
        return;

    _fireComponent(true, usesAt(*block, level, position), "onRedstoneUpdate", "BlockComponentRedstoneUpdateEvent",
                   [&](ScriptApi &api, JSValue event) {
                       JSContext *ctx = api.context();
                       api.fillBlockEvent(event, level, position);
                       JS_SetPropertyStr(ctx, event, "powerLevel", JS_NewInt32(ctx, power));
                       JS_SetPropertyStr(ctx, event, "previousPowerLevel", JS_NewInt32(ctx, previous));
                       if (api.surface().has("BlockComponentRedstoneUpdateEvent.firstUpdate"))
                           JS_SetPropertyStr(ctx, event, "firstUpdate", JS_NewBool(ctx, first));
                   });
}

bool ScriptEngine::beforeCustomBlockPlace(ServerPlayer &player, Level &level, const Vector3i &position, int32_t face,
                                          BlockState &placed) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(placed.mName);
    if (block == nullptr)
        return false;

    bool cancelled = false;
    BlockState chosen = placed;
    _fireComponent(
            true, CustomContentRegistry::componentsFor(*block, placed.mStates), "beforeOnPlayerPlace",
            "BlockComponentPlayerPlaceBeforeEvent",
            [&](ScriptApi &api, JSValue event) {
                JSContext *ctx = api.context();
                api.fillBlockEvent(event, level, position);
                JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
                JS_SetPropertyStr(ctx, event, "face", JS_NewString(ctx, directionName(face)));
                JS_SetPropertyStr(ctx, event, "permutationToPlace", api.makePermutation(placed));
                JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
            },
            [&](ScriptApi &api, JSValue event) {
                JSContext *ctx = api.context();
                JSValue cancel = JS_GetPropertyStr(ctx, event, "cancel");
                cancelled = JS_ToBool(ctx, cancel) == 1 || cancelled;
                JS_FreeValue(ctx, cancel);

                JSValue permutation = JS_GetPropertyStr(ctx, event, "permutationToPlace");
                BlockState read;
                if (api.readPermutation(permutation, read))
                    chosen = read;
                JS_FreeValue(ctx, permutation);
            });

    if (!cancelled)
        placed = chosen;
    return cancelled;
}

bool ScriptEngine::beforePlayerPlaceBlock(ServerPlayer &player, Level &level, const Vector3i &position, int32_t face,
                                          const Vector3f &faceLocation, const BlockState &placed) {
    return _emit("before.playerPlaceBlock", "WorldBeforeEvents.playerPlaceBlock", true,
                 [&](ScriptApi &api, JSValue event) {
                     JSContext *ctx = api.context();
                     api.fillBlockEvent(event, level, position);
                     JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
                     JS_SetPropertyStr(ctx, event, "face", JS_NewString(ctx, directionName(face)));
                     JS_SetPropertyStr(ctx, event, "faceLocation",
                                       vector3(ctx, faceLocation.x, faceLocation.y, faceLocation.z));
                     JS_SetPropertyStr(ctx, event, "permutationToPlace", api.makePermutation(placed));
                 });
}

void ScriptEngine::onCustomBlockPlaced(Level &level, const Vector3i &position, const BlockState &placed,
                                       const BlockState &previous) {
    // a new block starts without the power the one it replaced last saw
    const auto powers = mRedstonePower.find(&level);
    if (powers != mRedstonePower.end())
        powers->second.erase(RedstoneSystem::packPosition(position));
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(placed.mName);
    if (block == nullptr)
        return;

    // once for the server, not per pack: every pack sees the same custom block ticking
    _scheduleBlockTick(level, placed.mName, position);
    _fireComponent(true, CustomContentRegistry::componentsFor(*block, placed.mStates), "onPlace",
                   "BlockComponentOnPlaceEvent", [&](ScriptApi &api, JSValue event) {
                       api.fillBlockEvent(event, level, position);
                       JS_SetPropertyStr(api.context(), event, "previousBlock", api.makePermutation(previous));
                   });
}

void ScriptEngine::onCustomBlockStateChange(Level &level, const Vector3i &position, const BlockState &now,
                                            const BlockState &previous) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(now.mName);
    if (block == nullptr)
        return;

    _fireComponent(true, CustomContentRegistry::componentsFor(*block, now.mStates), "onBlockStateChange",
                   "BlockComponentBlockStateChangeEvent", [&](ScriptApi &api, JSValue event) {
                       api.fillBlockEvent(event, level, position);
                       JS_SetPropertyStr(api.context(), event, "previousPermutation", api.makePermutation(previous));
                   });
}

void ScriptEngine::onCustomBlockBreak(Level &level, const Vector3i &position, const BlockState &broken,
                                      const Actor *entitySource, const Vector3i *blockSource) {
    const CustomBlockDefinition *block = CustomContentRegistry::getInstance().findBlock(broken.mName);
    if (block == nullptr)
        return;

    mRedstonePower[&level].erase(RedstoneSystem::packPosition(position));
    _fireComponent(true, CustomContentRegistry::componentsFor(*block, broken.mStates), "onBreak",
                   "BlockComponentBlockBreakEvent", [&](ScriptApi &api, JSValue event) {
                       JSContext *ctx = api.context();
                       api.fillBlockEvent(event, level, position);
                       JS_SetPropertyStr(ctx, event, "brokenBlockPermutation", api.makePermutation(broken));
                       if (entitySource != nullptr)
                           JS_SetPropertyStr(ctx, event, "entitySource",
                                             api.makeEntity(const_cast<Actor &>(*entitySource)));
                       if (blockSource != nullptr)
                           JS_SetPropertyStr(ctx, event, "blockDestructionSource",
                                             api.makeBlock(level, blockSource->x, blockSource->y, blockSource->z));
                   });
}

bool ScriptEngine::onCustomItemUse(ServerPlayer &player, const ItemStack &used) {
    if (used.isAir() || used.mDefinition == nullptr)
        return false;
    const CustomItemDefinition *item = CustomContentRegistry::getInstance().findItem(used.mDefinition->getIdentifier());
    if (item == nullptr)
        return false;

    return _fireComponent(false, item->mCustomComponents, "onUse", "ItemComponentUseEvent",
                          [&](ScriptApi &api, JSValue event) {
                              JS_SetPropertyStr(api.context(), event, "source", api.makePlayer(player));
                              JS_SetPropertyStr(api.context(), event, "itemStack", api.makeItem(used));
                          });
}

namespace {
    // EntityContainerAccessEventOptions: entityFilter on the container, accessSourceFilter on who opened it
    bool acceptsContainerAccess(JSContext *ctx, JSValueConst options, JSValueConst container, JSValueConst source) {
        JSValue entityFilter = JS_GetPropertyStr(ctx, options, "entityFilter");
        bool accepted = ScriptApi::entityMatches(ctx, container, entityFilter);
        JS_FreeValue(ctx, entityFilter);
        JSValue sourceFilter = JS_GetPropertyStr(ctx, options, "accessSourceFilter");
        if (accepted && JS_IsObject(sourceFilter)) {
            JSValue filter = JS_GetPropertyStr(ctx, sourceFilter, "entityFilter");
            accepted = ScriptApi::entityMatches(ctx, source, filter);
            JS_FreeValue(ctx, filter);
        }
        JS_FreeValue(ctx, sourceFilter);
        return accepted;
    }
}

void ScriptEngine::_emitContainerAccess(const char *key, const char *signal, const char *sourceField, Actor &container,
                                        Actor &source) {
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers(key))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent(signal);
        JSValue entity = api->makeEntity(container);
        JSValue opener = api->makeEntity(source);
        JS_SetPropertyStr(ctx, event, "entity", JS_DupValue(ctx, entity));
        JSValue access = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, access, "entity", JS_DupValue(ctx, opener));
        JS_SetPropertyStr(ctx, event, sourceField, access);
        api->emitFiltered(key, event,
                          [&](JSValueConst options) { return acceptsContainerAccess(ctx, options, entity, opener); });
        JS_FreeValue(ctx, opener);
        JS_FreeValue(ctx, entity);
        _pumpJobs();
    }
}

void ScriptEngine::onEntityContainerOpened(Actor &container, Actor &source) {
    _emitContainerAccess("after.entityContainerOpened", "WorldAfterEvents.entityContainerOpened", "openSource",
                         container, source);
}

void ScriptEngine::onEntityContainerClosed(Actor &container, Actor &source) {
    _emitContainerAccess("after.entityContainerClosed", "WorldAfterEvents.entityContainerClosed", "closeSource",
                         container, source);
}

namespace {
    bool blockMatches(JSContext *ctx, JSValueConst options, const BlockState &state) {
        JSValue filter = JS_GetPropertyStr(ctx, options, "blockFilter");
        const bool accepted = !JS_IsObject(filter) || ScriptRayQueries::blockPassesFilter(ctx, state, filter);
        JS_FreeValue(ctx, filter);
        return accepted;
    }

    // BlockContainerAccessEventOptions: blockFilter on the container, accessSourceFilter on who opened it
    bool acceptsBlockContainerAccess(JSContext *ctx, JSValueConst options, const BlockState &state,
                                     JSValueConst source) {
        if (!blockMatches(ctx, options, state))
            return false;
        JSValue sourceFilter = JS_GetPropertyStr(ctx, options, "accessSourceFilter");
        bool accepted = true;
        if (JS_IsObject(sourceFilter)) {
            JSValue filter = JS_GetPropertyStr(ctx, sourceFilter, "entityFilter");
            accepted = ScriptApi::entityMatches(ctx, source, filter);
            JS_FreeValue(ctx, filter);
        }
        JS_FreeValue(ctx, sourceFilter);
        return accepted;
    }

    // PlayerBreakingBlockEventOptions
    bool acceptsBreakingBlock(JSContext *ctx, JSValueConst options, const BlockState &state, JSValueConst player) {
        if (!blockMatches(ctx, options, state))
            return false;
        JSValue filter = JS_GetPropertyStr(ctx, options, "playerFilter");
        const bool accepted = ScriptApi::entityMatches(ctx, player, filter);
        JS_FreeValue(ctx, filter);
        return accepted;
    }
}

void ScriptEngine::_emitBlockContainerAccess(const char *key, const char *signal, const char *sourceField,
                                             Level &level, const Vector3i &position, Actor &source) {
    const BlockState state = level.getBlockState(position.x, position.y, position.z);
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers(key))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent(signal);
        JS_SetPropertyStr(ctx, event, "block", api->makeBlock(level, position.x, position.y, position.z));
        JS_SetPropertyStr(ctx, event, "dimension", api->makeDimension(level));
        JSValue opener = api->makeEntity(source);
        JSValue access = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, access, "entity", JS_DupValue(ctx, opener));
        JS_SetPropertyStr(ctx, event, sourceField, access);
        api->emitFiltered(key, event, [&](JSValueConst options) {
            return acceptsBlockContainerAccess(ctx, options, state, opener);
        });
        JS_FreeValue(ctx, opener);
        _pumpJobs();
    }
}

void ScriptEngine::onBlockContainerOpened(Level &level, const Vector3i &position, Actor &source) {
    _emitBlockContainerAccess("after.blockContainerOpened", "WorldAfterEvents.blockContainerOpened", "openSource",
                              level, position, source);
}

void ScriptEngine::onBlockContainerClosed(Level &level, const Vector3i &position, Actor &source) {
    _emitBlockContainerAccess("after.blockContainerClosed", "WorldAfterEvents.blockContainerClosed", "closeSource",
                              level, position, source);
}

void ScriptEngine::_emitBreakingBlock(const char *key, const char *signal, ServerPlayer &player,
                                      const Vector3i &position, int32_t face, const double *progress) {
    if (mHost == nullptr)
        return;
    Level &level = mHost->getLevelFor(player);
    const BlockState state = level.getBlockState(position.x, position.y, position.z);
    const ItemStack held = player.getInventory().getItemInHand();
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers(key))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent(signal);
        JS_SetPropertyStr(ctx, event, "block", api->makeBlock(level, position.x, position.y, position.z));
        JS_SetPropertyStr(ctx, event, "dimension", api->makeDimension(level));
        JS_SetPropertyStr(ctx, event, "blockPermutation", api->makePermutation(state));
        JS_SetPropertyStr(ctx, event, "face", JS_NewString(ctx, directionName(face)));
        if (!held.isAir())
            JS_SetPropertyStr(ctx, event, "heldItemStack", api->makeItem(held));
        if (progress != nullptr)
            JS_SetPropertyStr(ctx, event, "breakProgress", JS_NewFloat64(ctx, *progress));
        JSValue source = api->makePlayer(player);
        JS_SetPropertyStr(ctx, event, "player", JS_DupValue(ctx, source));
        api->emitFiltered(key, event,
                          [&](JSValueConst options) { return acceptsBreakingBlock(ctx, options, state, source); });
        JS_FreeValue(ctx, source);
        _pumpJobs();
    }
}

void ScriptEngine::onPlayerStartBreakingBlock(ServerPlayer &player, const Vector3i &position, int32_t face) {
    _emitBreakingBlock("after.playerStartBreakingBlock", "WorldAfterEvents.playerStartBreakingBlock", player,
                       position, face, nullptr);
}

void ScriptEngine::onPlayerCancelBreakingBlock(ServerPlayer &player, const Vector3i &position, int32_t face,
                                               double progress) {
    const double clamped = std::min(std::max(progress, 0.0), 1.0);
    _emitBreakingBlock("after.playerCancelBreakingBlock", "WorldAfterEvents.playerCancelBreakingBlock", player,
                       position, face, &clamped);
}

void ScriptEngine::onItemStartUseOn(ServerPlayer &player, const Vector3i &position, int32_t face) {
    _emit("after.itemStartUseOn", "WorldAfterEvents.itemStartUseOn", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        const ItemStack held = player.getInventory().getItemInHand();
        JS_SetPropertyStr(ctx, event, "block",
                          api.makeBlock(api.host().getLevelFor(player), position.x, position.y, position.z));
        JS_SetPropertyStr(ctx, event, "blockFace", JS_NewString(ctx, directionName(face)));
        if (!held.isAir())
            JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(held));
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
    });
}

void ScriptEngine::onItemStopUseOn(ServerPlayer &player, const Vector3i &position) {
    _emit("after.itemStopUseOn", "WorldAfterEvents.itemStopUseOn", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        const ItemStack held = player.getInventory().getItemInHand();
        JS_SetPropertyStr(ctx, event, "block",
                          api.makeBlock(api.host().getLevelFor(player), position.x, position.y, position.z));
        if (!held.isAir())
            JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(held));
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
    });
}

void ScriptEngine::onSoundCompleted(const std::string &soundInstanceId) {
    _emit("after.soundCompleted", "WorldAfterEvents.soundCompleted", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "soundInstanceId", JS_NewString(api.context(), soundInstanceId.c_str()));
    });
}

void ScriptEngine::onPlayerInputPermissionCategoryChange(ServerPlayer &player, int32_t category, bool enabled) {
    _emit("after.playerInputPermissionCategoryChange", "WorldAfterEvents.playerInputPermissionCategoryChange", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "category", JS_NewInt32(ctx, category));
              JS_SetPropertyStr(ctx, event, "enabled", JS_NewBool(ctx, enabled));
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
          });
}

void ScriptEngine::onItemStartUse(ServerPlayer &player, const ItemStack &used, int32_t useDuration) {
    if (used.isAir())
        return;
    _emit("after.itemStartUse", "WorldAfterEvents.itemStartUse", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(used));
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "useDuration", JS_NewInt32(ctx, useDuration));
    });
}

void ScriptEngine::onItemStopUse(ServerPlayer &player, const ItemStack &used, int32_t useDuration, bool released) {
    const auto fill = [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(used));
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "useDuration", JS_NewInt32(ctx, useDuration < 0 ? 0 : useDuration));
    };
    if (released && !used.isAir() && used.mDefinition != nullptr) {
        // item custom components hear it before the world after events
        const CustomItemDefinition *item =
                CustomContentRegistry::getInstance().findItem(used.mDefinition->getIdentifier());
        if (item != nullptr)
            _fireComponent(false, item->mCustomComponents, "onReleaseUse", "ItemComponentReleaseUseEvent",
                           [&](ScriptApi &api, JSValue event) {
                               JSContext *ctx = api.context();
                               JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(used));
                               JS_SetPropertyStr(ctx, event, "remainingUseDuration",
                                                 JS_NewInt32(ctx, useDuration < 0 ? 0 : useDuration));
                               JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
                           });
    }
    if (released)
        _emit("after.itemReleaseUse", "WorldAfterEvents.itemReleaseUse", false, fill);
    _emit("after.itemStopUse", "WorldAfterEvents.itemStopUse", false, fill);
}

bool ScriptEngine::beforeEntityItemPickup(Actor &collector, Actor &item, const ItemStack &picked) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.entityItemPickup"))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.entityItemPickup");
        JSValue entity = api->makeEntity(collector);
        JS_SetPropertyStr(ctx, event, "entity", JS_DupValue(ctx, entity));
        JS_SetPropertyStr(ctx, event, "item", api->makeEntity(item));
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        cancelled = api->emitFiltered("before.entityItemPickup", event, [&](JSValueConst options) {
            return acceptsEntityItem(ctx, options, entity, picked);
        }) || cancelled;
        JS_FreeValue(ctx, entity);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onEntityItemPickup(Actor &collector, const ItemStack &picked) {
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("after.entityItemPickup"))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldAfterEvents.entityItemPickup");
        JSValue entity = api->makeEntity(collector);
        JS_SetPropertyStr(ctx, event, "entity", JS_DupValue(ctx, entity));
        JSValue items = JS_NewArray(ctx);
        JS_SetPropertyUint32(ctx, items, 0, api->makeItem(picked));
        JS_SetPropertyStr(ctx, event, "items", items);
        api->emitFiltered("after.entityItemPickup", event,
                          [&](JSValueConst options) { return acceptsEntityItem(ctx, options, entity, picked); });
        JS_FreeValue(ctx, entity);
        _pumpJobs();
    }
}

void ScriptEngine::onItemCompleteUse(ServerPlayer &player, const ItemStack &used, int32_t useDuration) {
    if (used.isAir() || used.mDefinition == nullptr)
        return;
    // ScriptDeferredEventCoordinator flushes item custom components before world after events
    const CustomItemDefinition *item = CustomContentRegistry::getInstance().findItem(used.mDefinition->getIdentifier());
    if (item != nullptr) {
        _fireComponent(false, item->mCustomComponents, "onCompleteUse", "ItemComponentCompleteUseEvent",
                       [&](ScriptApi &api, JSValue event) {
                           JS_SetPropertyStr(api.context(), event, "source", api.makePlayer(player));
                           JS_SetPropertyStr(api.context(), event, "itemStack", api.makeItem(used));
                       });
    }
    _emit("after.itemCompleteUse", "WorldAfterEvents.itemCompleteUse", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(used));
        JS_SetPropertyStr(ctx, event, "source", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "useDuration", JS_NewInt32(ctx, useDuration));
    });
}

void ScriptEngine::onItemConsume(ServerPlayer &player, const ItemStack &used) {
    if (used.isAir() || used.mDefinition == nullptr)
        return;
    const CustomItemDefinition *item = CustomContentRegistry::getInstance().findItem(used.mDefinition->getIdentifier());
    // the game subscribes onConsume to the food component's signal only
    if (item == nullptr || !item->mIsFood)
        return;

    _fireComponent(false, item->mCustomComponents, "onConsume", "ItemComponentConsumeEvent",
                   [&](ScriptApi &api, JSValue event) {
                       JS_SetPropertyStr(api.context(), event, "source", api.makePlayer(player));
                       JS_SetPropertyStr(api.context(), event, "itemStack", api.makeItem(used));
                   });
}

int32_t ScriptEngine::onItemHitEntity(ServerPlayer &attacker, Actor &target, bool hadEffect, int32_t durabilityDamage) {
    const CustomItemDefinition *item = heldCustomItem(attacker);
    if (item == nullptr)
        return durabilityDamage;

    const ItemStack held = attacker.getInventory().getItemInHand();
    // before the hit: item custom component after events wait for ScriptDeferredEventCoordinator's flush,
    // onBeforeDurabilityDamage runs in place to read durabilityDamage back
    _fireComponent(
            false, item->mCustomComponents, "onBeforeDurabilityDamage", "ItemComponentBeforeDurabilityDamageEvent",
            [&](ScriptApi &api, JSValue event) {
                JSContext *ctx = api.context();
                JS_SetPropertyStr(ctx, event, "attackingEntity", api.makePlayer(attacker));
                JS_SetPropertyStr(ctx, event, "hitEntity", api.makeEntity(target));
                JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(held));
                JS_SetPropertyStr(ctx, event, "durabilityDamage", JS_NewInt32(ctx, durabilityDamage));
            },
            [&](ScriptApi &api, JSValue event) {
                JSContext *ctx = api.context();
                JSValue value = JS_GetPropertyStr(ctx, event, "durabilityDamage");
                double damage = 0.0;
                if (JS_ToFloat64(ctx, &damage, value) == 0 && std::isfinite(damage) && damage >= 0.0
                    && damage <= INT32_MAX)
                    durabilityDamage = (int32_t) damage;
                JS_FreeValue(ctx, value);
            });
    _fireComponent(false, item->mCustomComponents, "onHitEntity", "ItemComponentHitEntityEvent",
                   [&](ScriptApi &api, JSValue event) {
                       JSContext *ctx = api.context();
                       JS_SetPropertyStr(ctx, event, "attackingEntity", api.makePlayer(attacker));
                       JS_SetPropertyStr(ctx, event, "hitEntity", api.makeEntity(target));
                       JS_SetPropertyStr(ctx, event, "hadEffect", JS_NewBool(ctx, hadEffect));
                       JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(held));
                   });

    return durabilityDamage;
}

void ScriptEngine::onEntitySpawn(Actor &entity, const char *cause) {
    _emit("after.entitySpawn", "WorldAfterEvents.entitySpawn", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
        JS_SetPropertyStr(api.context(), event, "cause", JS_NewString(api.context(), cause));
    });
}

void ScriptEngine::beforeEntityRemove(Actor &entity) {
    _emit("before.entityRemove", "WorldBeforeEvents.entityRemove", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "removedEntity", api.makeEntity(entity));
    });
}

void ScriptEngine::onEntityRemove(const Actor &entity) {
    for (std::unique_ptr<ScriptApi> &api: mApis)
        api->forgetEntity(entity.getRuntimeId());

    _emit("after.entityRemove", "WorldAfterEvents.entityRemove", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "removedEntityId", string(ctx, std::to_string(entity.getUniqueId())));
        JS_SetPropertyStr(ctx, event, "typeId", JS_NewString(ctx, entity.getIdentifier()));
    });
}

void ScriptEngine::onEntityLoad(Actor &entity) {
    _emit("after.entityLoad", "WorldAfterEvents.entityLoad", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
    });
}

bool ScriptEngine::beforePlayerInteractWithBlock(ServerPlayer &player, const ItemUseTransaction &use) {
    if (mHost == nullptr || !hasSubscribers("before.playerInteractWithBlock"))
        return false;
    Level &level = mHost->getLevelFor(player);
    const ItemStack before = player.getInventory().getItemInHand();
    return _emit("before.playerInteractWithBlock", "WorldBeforeEvents.playerInteractWithBlock", true,
                 [&](ScriptApi &api, JSValue event) {
                     fillBlockClick(api, event, level, use);
                     JSContext *ctx = api.context();
                     JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
                     JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(before));
                     JS_SetPropertyStr(ctx, event, "isFirstEvent", JS_NewBool(ctx, isFirstBlockClick(use)));
                 });
}

bool ScriptEngine::beforeEntityHurt(Actor &hurtEntity, float &damage, const ActorDamageSource &source) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.entityHurt"))
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.entityHurt");
        JS_SetPropertyStr(ctx, event, "hurtEntity", api->makeEntity(hurtEntity));
        JS_SetPropertyStr(ctx, event, "damage", JS_NewFloat64(ctx, damage));
        JS_SetPropertyStr(ctx, event, "damageSource", api->makeDamageSource(source));
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        JS_DupValue(ctx, event);
        cancelled = api->emit("before.entityHurt", event) || cancelled;

        JSValue value = JS_GetPropertyStr(ctx, event, "damage");
        double rewritten = damage;
        if (JS_ToFloat64(ctx, &rewritten, value) == 0 && std::isfinite(rewritten))
            damage = (float) rewritten;
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, event);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onEntityHurt(Actor &hurtEntity, float damage, const ActorDamageSource &source) {
    _emit("after.entityHurt", "WorldAfterEvents.entityHurt", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "hurtEntity", api.makeEntity(hurtEntity));
        JS_SetPropertyStr(ctx, event, "damage", JS_NewFloat64(ctx, damage));
        JS_SetPropertyStr(ctx, event, "damageSource", api.makeDamageSource(source));
    });
}

void ScriptEngine::onEntityDie(Actor &deadEntity, const ActorDamageSource &source) {
    _emit("after.entityDie", "WorldAfterEvents.entityDie", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "deadEntity", api.makeEntity(deadEntity));
        JS_SetPropertyStr(api.context(), event, "damageSource", api.makeDamageSource(source));
    });
}

bool ScriptEngine::beforeEffectAdd(Actor &entity, MobEffectInstance &effect) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.effectAdd"))
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.effectAdd");
        JS_SetPropertyStr(ctx, event, "entity", api->makeEntity(entity));
        JS_SetPropertyStr(ctx, event, "effectType", string(ctx, ScriptApi::effectTypeId(effect.mId)));
        JS_SetPropertyStr(ctx, event, "duration", JS_NewInt32(ctx, effect.mDuration));
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        JS_DupValue(ctx, event);
        cancelled = api->emit("before.effectAdd", event) || cancelled;

        JSValue value = JS_GetPropertyStr(ctx, event, "duration");
        int32_t duration = effect.mDuration;
        if (JS_ToInt32(ctx, &duration, value) == 0)
            effect.mDuration = duration;
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, event);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onEffectAdd(Actor &entity, const MobEffectInstance &effect) {
    _emit("after.effectAdd", "WorldAfterEvents.effectAdd", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
        JS_SetPropertyStr(api.context(), event, "effect", api.makeEffect(entity, effect.mId));
    });
}

bool ScriptEngine::beforePlayerInteractWithEntity(ServerPlayer &player, Actor &target) {
    return _emit("before.playerInteractWithEntity", "WorldBeforeEvents.playerInteractWithEntity", true,
                 [&](ScriptApi &api, JSValue event) {
                     JSContext *ctx = api.context();
                     JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
                     JS_SetPropertyStr(ctx, event, "target", api.makeEntity(target));
                     JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(player.getInventory().getItemInHand()));
                 });
}

void ScriptEngine::onPlayerUseNameTag(ServerPlayer &player, Actor &named, const std::string &newName,
                                      const std::string &previousName) {
    _emit("after.playerUseNameTag", "WorldAfterEvents.playerUseNameTag", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "entityNamed", api.makeEntity(named));
        JS_SetPropertyStr(ctx, event, "newName", JS_NewString(ctx, newName.c_str()));
        if (!previousName.empty())
            JS_SetPropertyStr(ctx, event, "previousName", JS_NewString(ctx, previousName.c_str()));
    });
}

bool ScriptEngine::beforeItemUse(ServerPlayer &player) {
    const ItemStack held = player.getInventory().getItemInHand();
    if (held.isAir() || held.mDefinition == nullptr)
        return false;

    return _emit("before.itemUse", "WorldBeforeEvents.itemUse", true, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "source", api.makePlayer(player));
        JS_SetPropertyStr(api.context(), event, "itemStack", api.makeItem(held));
    });
}

void ScriptEngine::onPlayerInteractWithEntity(ServerPlayer &player, Actor &target, const ItemStack &before) {
    _emit("after.playerInteractWithEntity", "WorldAfterEvents.playerInteractWithEntity", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
              JS_SetPropertyStr(ctx, event, "target", api.makeEntity(target));
              JS_SetPropertyStr(ctx, event, "beforeItemStack", api.makeItem(before));
              JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(player.getInventory().getItemInHand()));
          });
}

void ScriptEngine::trackPlayerItems(ServerPlayer *player) {
    if (mHost == nullptr || mApis.empty())
        return;
    bool inventory = false;
    bool cursor = false;
    for (const auto &api: mApis) {
        inventory |= api->hasSubscribers("after.playerInventoryItemChange");
        cursor |= api->hasSubscribers("after.playerCursorItemGrab") || api->hasSubscribers("after.playerCursorItemRelease");
    }
    if (player != nullptr) {
        player->getInventory().trackItemChanges(inventory, cursor);
        return;
    }
    for (auto &entry: mHost->getPlayers()) {
        if (entry.second.isSpawned())
            entry.second.getInventory().trackItemChanges(inventory, cursor);
    }
}

void ScriptEngine::_emitPlayerItemChanges() {
    if (mHost == nullptr || mApis.empty())
        return;
    struct PendingChanges {
        NetworkIdentifier mId;
        uint64_t mRuntimeId;
        std::vector<PlayerInventory::ItemChange> mChanges;
    };
    std::vector<PendingChanges> pending;
    auto &players = mHost->getPlayers();
    for (auto &entry: players) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned())
            continue;
        auto changes = player.getInventory().takeItemChanges();
        if (!changes.empty())
            pending.push_back({entry.first, player.getRuntimeId(), std::move(changes)});
    }
    for (const auto &[id, runtimeId, changes]: pending) {
        const auto live = [&]() -> ServerPlayer * {
            const auto found = players.find(id);
            if (found == players.end() || !found->second.isSpawned() || found->second.getRuntimeId() != runtimeId)
                return nullptr;
            return &found->second;
        };
        for (const auto &change: changes) {
            if (live() == nullptr)
                break;
            if (change.mContainer == ContainerSlotType::Inventory) {
                for (const auto &api: mApis) {
                    if (!api->hasSubscribers("after.playerInventoryItemChange"))
                        continue;
                    _arm();
                    ServerPlayer *player = live();
                    if (player == nullptr)
                        break;
                    api->emitInventoryItemChange(*player, change.mSlot, change.mBefore, change.mAfter);
                }
                _pumpJobs();
                continue;
            }

            const ItemStack &before = change.mBefore;
            const ItemStack &after = change.mAfter;
            const int shared = PlayerInventory::canStack(before, after) ? std::min(before.mCount, after.mCount) : 0;
            const auto emitCursor = [&](const char *key, const char *signal, const ItemStack &stack) {
                if (stack.isAir() || stack.mCount <= shared)
                    return;
                ItemStack moved = stack;
                moved.mCount -= shared;
                for (const auto &api: mApis) {
                    if (!api->hasSubscribers(key))
                        continue;
                    _arm();
                    ServerPlayer *player = live();
                    if (player == nullptr)
                        return;
                    JSContext *ctx = api->context();
                    JSValue event = api->makeEvent(signal);
                    JS_SetPropertyStr(ctx, event, "player", api->makePlayer(*player));
                    JS_SetPropertyStr(ctx, event, "item", api->makeItem(moved));
                    api->emit(key, event);
                }
                _pumpJobs();
            };
            emitCursor("after.playerCursorItemRelease", "WorldAfterEvents.playerCursorItemRelease", before);
            emitCursor("after.playerCursorItemGrab", "WorldAfterEvents.playerCursorItemGrab", after);
        }
    }
}

void ScriptEngine::onPlayerCraftRecipe(ServerPlayer &player, const ItemStack &crafted, const Vector3i *blockPosition) {
    if (mHost == nullptr)
        return;
    _emit("after.playerCraftRecipe", "WorldAfterEvents.playerCraftRecipe", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "itemStack", api.makeItem(crafted));
        if (blockPosition != nullptr) {
            Level &level = mHost->getLevelFor(player);
            JS_SetPropertyStr(ctx, event, "block",
                              api.makeBlock(level, blockPosition->x, blockPosition->y, blockPosition->z));
        }
    });
}

void ScriptEngine::onEntitySneak(Actor &entity, bool started) {
    const char *key = started ? "after.entityStartSneaking" : "after.entityStopSneaking";
    const char *signal = started ? "WorldAfterEvents.entityStartSneaking" : "WorldAfterEvents.entityStopSneaking";
    _emit(key, signal, false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
    });
}

bool ScriptEngine::beforeEntityTamed(Actor &entity, Actor &tamer) {
    return _emit("before.entityTamed", "WorldBeforeEvents.entityTamed", true, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
        JS_SetPropertyStr(api.context(), event, "tamingEntity", api.makeEntity(tamer));
    });
}

void ScriptEngine::onEntityTamed(Actor &entity, Actor &tamer) {
    _emit("after.entityTamed", "WorldAfterEvents.entityTamed", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "entity", api.makeEntity(entity));
        JS_SetPropertyStr(api.context(), event, "tamingEntity", api.makeEntity(tamer));
    });
}

void ScriptEngine::onDataDrivenEntityTrigger(Actor &entity, const std::string &eventId,
                                             const std::vector<std::string> &added,
                                             const std::vector<std::string> &removed) {
    _emit("after.dataDrivenEntityTrigger", "WorldAfterEvents.dataDrivenEntityTrigger", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "entity", api.makeEntity(entity));
              JS_SetPropertyStr(ctx, event, "eventId", string(ctx, eventId));
              JS_SetPropertyStr(ctx, event, "getModifiers", api.makeModifiersGetter(added, removed));
          });
}

void ScriptEngine::onEntityUpgrade(MobActor &entity, const std::string &upgradeId,
                                   const std::vector<std::string> &added, const std::vector<std::string> &removed) {
    _emit("after.entityUpgrade", "WorldAfterEvents.entityUpgrade", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "entity", api.makeActor(entity));
        JS_SetPropertyStr(ctx, event, "upgradeId", string(ctx, upgradeId));
        JS_SetPropertyStr(ctx, event, "getModifiers", api.makeModifiersGetter(added, removed));
    });
}

bool ScriptEngine::beforePlayerGameModeChange(ServerPlayer &player, int32_t fromGameMode, int32_t &toGameMode) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.playerGameModeChange"))
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.playerGameModeChange");
        JS_SetPropertyStr(ctx, event, "player", api->makePlayer(player));
        JS_SetPropertyStr(ctx, event, "fromGameMode", JS_NewString(ctx, api->gameModeName(fromGameMode)));
        JS_SetPropertyStr(ctx, event, "toGameMode", JS_NewString(ctx, api->gameModeName(toGameMode)));
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        JS_DupValue(ctx, event);
        cancelled = api->emit("before.playerGameModeChange", event) || cancelled;

        JSValue value = JS_GetPropertyStr(ctx, event, "toGameMode");
        const int32_t parsed = api->parseGameMode(toString(ctx, value));
        if (parsed >= 0)
            toGameMode = parsed;
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, event);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onPlayerGameModeChange(ServerPlayer &player, int32_t fromGameMode, int32_t toGameMode) {
    _emit("after.playerGameModeChange", "WorldAfterEvents.playerGameModeChange", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
              JS_SetPropertyStr(ctx, event, "fromGameMode", JS_NewString(ctx, api.gameModeName(fromGameMode)));
              JS_SetPropertyStr(ctx, event, "toGameMode", JS_NewString(ctx, api.gameModeName(toGameMode)));
          });
}

void ScriptEngine::onPlayerDimensionChange(ServerPlayer &player, const Level &from, const Vector3f &fromLocation,
                                           const Level &to, const Vector3f &toLocation, DimensionChangeCause cause) {
    static const char *const SOURCES[] = {"Portal", "TeleportCommand", "PlayerRespawn", "Unknown"};
    _emit("after.playerDimensionChange", "WorldAfterEvents.playerDimensionChange", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              if (api.surface().has("PlayerDimensionChangeAfterEvent.source"))
                  JS_SetPropertyStr(ctx, event, "source", JS_NewString(ctx, SOURCES[(size_t) cause]));
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
              JS_SetPropertyStr(ctx, event, "fromDimension", api.makeDimension(from));
              JS_SetPropertyStr(ctx, event, "fromLocation",
                                vector3(ctx, fromLocation.x, fromLocation.y, fromLocation.z));
              JS_SetPropertyStr(ctx, event, "toDimension", api.makeDimension(to));
              JS_SetPropertyStr(ctx, event, "toLocation", vector3(ctx, toLocation.x, toLocation.y, toLocation.z));
          });
}

void ScriptEngine::onPortalActivate(const Level &level, const Vector3i &position, ServerPlayer *player) {
    _emit("after.portalActivate", "WorldAfterEvents.portalActivate", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "dimension", api.makeDimension(level));
        JS_SetPropertyStr(ctx, event, "location",
                          vector3(ctx, (float) position.x, (float) position.y, (float) position.z));
        if (player != nullptr)
            JS_SetPropertyStr(ctx, event, "player", api.makePlayer(*player));
    });
}

void ScriptEngine::onVirtualContainerItemChange(ServerPlayer &player,
                                                const std::shared_ptr<VirtualContainer> &container, int slot,
                                                const ItemStack &before, const ItemStack &after) {
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (api.get() != container->getOwner() || !api->hasSubscribers("after.virtualContainerItemChange"))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldAfterEvents.virtualContainerItemChange");
        JS_SetPropertyStr(ctx, event, "container", api->virtualContainerObject(container));
        JS_SetPropertyStr(ctx, event, "player", api->makePlayer(player));
        JS_SetPropertyStr(ctx, event, "slot", JS_NewInt32(ctx, slot));
        if (!before.isAir() && before.mDefinition != nullptr)
            JS_SetPropertyStr(ctx, event, "beforeItemStack", api->makeItem(before));
        if (!after.isAir() && after.mDefinition != nullptr)
            JS_SetPropertyStr(ctx, event, "itemStack", api->makeItem(after));
        ScriptApi &owner = *api;
        api->emitFiltered("after.virtualContainerItemChange", event,
                          [&](JSValueConst options) { return owner.acceptsVirtualContainer(options, *container); });
        _pumpJobs();
    }
}

void ScriptEngine::onVirtualContainerClose(ServerPlayer &player, const std::shared_ptr<VirtualContainer> &container,
                                           VirtualContainerCloseReason reason) {
    static const char *const REASONS[] = {"PlayerClosed",     "PlayerDied",   "PlayerLeft",
                                          "PlayerSpectating", "ServerClosed", "UserBusy"};
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (api.get() != container->getOwner())
            continue;
        if (api->hasSubscribers("after.virtualContainerClose")) {
            _arm();
            JSContext *ctx = api->context();
            JSValue event = api->makeEvent("WorldAfterEvents.virtualContainerClose");
            JS_SetPropertyStr(ctx, event, "container", api->virtualContainerObject(container));
            JSValue items = JS_NewArray(ctx);
            for (int slot = 0; slot < container->getContainerSize(); ++slot) {
                const ItemStack &item = container->getContainerItem(slot);
                JS_SetPropertyUint32(ctx, items, (uint32_t) slot,
                                     item.isAir() || item.mDefinition == nullptr ? JS_UNDEFINED : api->makeItem(item));
            }
            JS_SetPropertyStr(ctx, event, "items", items);
            JS_SetPropertyStr(ctx, event, "player", api->makePlayer(player));
            JS_SetPropertyStr(ctx, event, "reason", JS_NewString(ctx, REASONS[(size_t) reason]));
            ScriptApi &owner = *api;
            api->emitFiltered("after.virtualContainerClose", event,
                              [&](JSValueConst options) { return owner.acceptsVirtualContainer(options, *container); });
            _pumpJobs();
        }
        // no screen shows it any more: its events no longer need the object the pack opened it with
        if (mHost != nullptr && mHost->getVirtualContainerViewers(*container).empty())
            api->forgetVirtualContainer(container.get());
    }
}

void ScriptEngine::onPlayerEmote(ServerPlayer &player, const std::string &personaPieceId) {
    _emit("after.playerEmote", "WorldAfterEvents.playerEmote", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "player", api.makePlayer(player));
        JS_SetPropertyStr(api.context(), event, "personaPieceId", string(api.context(), personaPieceId));
    });
}

void ScriptEngine::onPlayerInputModeChange(ServerPlayer &player, const char *previous, const char *current) {
    _emit("after.playerInputModeChange", "WorldAfterEvents.playerInputModeChange", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
              JS_SetPropertyStr(ctx, event, "previousInputModeUsed", JS_NewString(ctx, previous));
              JS_SetPropertyStr(ctx, event, "newInputModeUsed", JS_NewString(ctx, current));
          });
}

void ScriptEngine::onPlayerButtonInput(ServerPlayer &player, const char *button, bool pressed) {
    _emit("after.playerButtonInput", "WorldAfterEvents.playerButtonInput", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "button", JS_NewString(ctx, button));
        JS_SetPropertyStr(ctx, event, "newButtonState", JS_NewString(ctx, pressed ? "Pressed" : "Released"));
    });
}

void ScriptEngine::onPlayerSwingStart(ServerPlayer &player, const char *source) {
    _emit("after.playerSwingStart", "WorldAfterEvents.playerSwingStart", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
        JS_SetPropertyStr(ctx, event, "heldItemStack", api.makeItem(player.getInventory().getItemInHand()));
        JS_SetPropertyStr(ctx, event, "swingSource", JS_NewString(ctx, source));
    });
}

void ScriptEngine::beforePlayerLeave(ServerPlayer &player) {
    _emit("before.playerLeave", "WorldBeforeEvents.playerLeave", false, [&](ScriptApi &api, JSValue event) {
        JS_SetPropertyStr(api.context(), event, "player", api.makePlayer(player));
    });
}

namespace {
    const char *const HEAL_CAUSES[] = {"Heal", "Regeneration", "SelfHeal", "TotemOfUndying"};
}

bool ScriptEngine::_beforeHeal(Actor &entity, float &amount, int32_t cause) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.entityHeal"))
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.entityHeal");
        JS_SetPropertyStr(ctx, event, "healedEntity", api->makeEntity(entity));
        JS_SetPropertyStr(ctx, event, "healing", JS_NewFloat64(ctx, amount));
        JS_SetPropertyStr(ctx, event, "healSource", api->makeHealSource(HEAL_CAUSES[cause]));
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        JS_DupValue(ctx, event);
        cancelled = api->emit("before.entityHeal", event) || cancelled;

        JSValue value = JS_GetPropertyStr(ctx, event, "healing");
        double healing = amount;
        if (JS_ToFloat64(ctx, &healing, value) == 0 && std::isfinite(healing))
            amount = (float) healing;
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, event);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::_onHeal(Actor &entity, float amount, int32_t cause) {
    _emit("after.entityHeal", "WorldAfterEvents.entityHeal", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "healedEntity", api.makeEntity(entity));
        JS_SetPropertyStr(ctx, event, "healing", JS_NewFloat64(ctx, amount));
        JS_SetPropertyStr(ctx, event, "healSource", api.makeHealSource(HEAL_CAUSES[cause]));
    });
}

void ScriptEngine::_onHealthChanged(Actor &entity, float oldValue, float newValue) {
    _emit("after.entityHealthChanged", "WorldAfterEvents.entityHealthChanged", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "entity", api.makeEntity(entity));
              JS_SetPropertyStr(ctx, event, "oldValue", JS_NewFloat64(ctx, oldValue));
              JS_SetPropertyStr(ctx, event, "newValue", JS_NewFloat64(ctx, newValue));
          });
}

void ScriptEngine::onGameRuleChange(const std::string &rule, bool isBool, bool boolValue, int32_t intValue) {
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("after.gameRuleChange"))
            continue;

        std::string official;
        for (const auto &value: api->surface().enumValues("GameRule")) {
            std::string lower = value.second;
            std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
            if (lower == rule)
                official = value.second;
        }
        if (official.empty())
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldAfterEvents.gameRuleChange");
        JS_SetPropertyStr(ctx, event, "rule", string(ctx, official));
        JS_SetPropertyStr(ctx, event, "value", isBool ? JS_NewBool(ctx, boolValue) : JS_NewInt32(ctx, intValue));
        api->emit("after.gameRuleChange", event);
        _pumpJobs();
    }
}

bool ScriptEngine::beforeWeatherChange(const std::string &previousWeather, std::string &newWeather, int32_t &duration) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.weatherChange"))
            continue;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.weatherChange");
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        JS_SetPropertyStr(ctx, event, "duration", JS_NewInt32(ctx, duration));
        JS_SetPropertyStr(ctx, event, "newWeather", string(ctx, newWeather));
        JS_SetPropertyStr(ctx, event, "previousWeather", string(ctx, previousWeather));

        // emit frees the event: keep it to read back what the subscribers changed
        JS_DupValue(ctx, event);
        cancelled = api->emit("before.weatherChange", event) || cancelled;

        JSValue weatherValue = JS_GetPropertyStr(ctx, event, "newWeather");
        const std::string weather = toString(ctx, weatherValue);
        JS_FreeValue(ctx, weatherValue);
        if (weather == "Clear" || weather == "Rain" || weather == "Thunder")
            newWeather = weather;

        JSValue durationValue = JS_GetPropertyStr(ctx, event, "duration");
        double ticks = 0;
        if (JS_ToFloat64(ctx, &ticks, durationValue) == 0 && std::isfinite(ticks) && ticks >= 1 && ticks <= INT32_MAX)
            duration = (int32_t) ticks;
        JS_FreeValue(ctx, durationValue);
        JS_FreeValue(ctx, event);
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onWeatherChange(const std::string &dimension, const std::string &previousWeather,
                                   const std::string &newWeather) {
    _emit("after.weatherChange", "WorldAfterEvents.weatherChange", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "dimension", string(ctx, dimension));
        JS_SetPropertyStr(ctx, event, "newWeather", string(ctx, newWeather));
        JS_SetPropertyStr(ctx, event, "previousWeather", string(ctx, previousWeather));
    });
}

void ScriptEngine::onClientScriptMessage(ServerPlayer &player, const std::string &id, const std::string &message) {
    _emit("after.messageReceive", "WorldAfterEvents.messageReceive", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "id", string(ctx, id));
        JS_SetPropertyStr(ctx, event, "message", string(ctx, message));
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
    });
}

void ScriptEngine::onPackSettingChange(const Uuid &packId, const std::string &name, const PackSettingValue &value) {
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        if (Uuid::fromString(api->packUuid()) != packId)
            continue;

        const PackSetting *setting = api->applyPackSetting(name, value);
        if (setting == nullptr || !api->hasSubscribers("after.packSettingChange"))
            return;

        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldAfterEvents.packSettingChange");
        JS_SetPropertyStr(ctx, event, "settingName", string(ctx, name));
        JS_SetPropertyStr(ctx, event, "settingValue", api->makePackSettingValue(*setting));
        api->emit("after.packSettingChange", event);
        _pumpJobs();
        return;
    }
}

void ScriptEngine::emitScriptEvent(const std::string &id, const std::string &message, const ScriptEventOrigin &origin) {
    _emit(ScriptApi::SCRIPT_EVENT_KEY, "SystemAfterEvents.scriptEventReceive", false,
          [&](ScriptApi &api, JSValue event) {
              JSContext *ctx = api.context();
              JS_SetPropertyStr(ctx, event, "id", string(ctx, id));
              JS_SetPropertyStr(ctx, event, "message", string(ctx, message));
              JS_SetPropertyStr(ctx, event, "sourceType", string(ctx, origin.mSourceType));
              if (origin.mSourceEntity != nullptr)
                  JS_SetPropertyStr(ctx, event, "sourceEntity", api.makeEntity(*origin.mSourceEntity));
              if (origin.mInitiator != nullptr)
                  JS_SetPropertyStr(ctx, event, "initiator", api.makeEntity(*origin.mInitiator));
              if (origin.mBlockLevel != nullptr)
                  JS_SetPropertyStr(ctx, event, "sourceBlock",
                                    api.makeBlock(*origin.mBlockLevel, origin.mBlockPosition.x, origin.mBlockPosition.y,
                                                  origin.mBlockPosition.z));
          });
}

void ScriptEngine::queueScriptEvent(const std::string &id, const std::string &message) {
    mQueuedScriptEvents.emplace_back(id, message);
}

void ScriptEngine::tick(int64_t currentTick) {
    trackPlayerItems();
    std::vector<std::pair<std::string, std::string>> queued;
    queued.swap(mQueuedScriptEvents);
    for (const auto &event: queued)
        emitScriptEvent(event.first, event.second);

    // every clock stands still without the daylight cycle
    if (mHost == nullptr || mHost->getWorlds().getDefault().getOverworld().getGameRules().getBool("dodaylightcycle"))
        mClocks.tick();
    if (currentTick - mLastClockSync >= WorldClockSystem::SYNC_INTERVAL_TICKS) {
        mLastClockSync = currentTick;
        SyncWorldClocksPacket packet;
        mClocks.writeStates(packet);
        _broadcastClocks(packet);
    }

    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        const int64_t start = nowMs();
        api->tick(currentTick);
        if (mHangSerial != mArmSerial)
            api->recordTickTiming(nowMs() - start);
    }
    _pumpJobs();
    // after the packs ticked their running tests
    _arm();
    mGameTests.tick();
    _pumpJobs();
    _emitPlayerItemChanges();
    reportRejections(this, mRuntime);
}

namespace {
    // getImpactedBlocks and setImpactedBlocks of the explosion events share the holder's blocks array
    JSValue impactedGet(JSContext *ctx, JSValueConst, int, JSValueConst *, int, JSValue *data) {
        JSValue blocks = JS_GetPropertyStr(ctx, data[0], "blocks");
        JSAtom slice = JS_NewAtom(ctx, "slice");
        JSValue copy = JS_Invoke(ctx, blocks, slice, 0, nullptr);
        JS_FreeAtom(ctx, slice);
        JS_FreeValue(ctx, blocks);
        return copy;
    }

    JSValue impactedSet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int, JSValue *data) {
        if (argc < 1 || !JS_IsArray(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        JS_SetPropertyStr(ctx, data[0], "blocks", JS_DupValue(ctx, argv[0]));
        return JS_UNDEFINED;
    }

    JSValue blockArray(ScriptApi &api, const Level &level, const std::vector<Vector3i> &blocks) {
        JSContext *ctx = api.context();
        JSValue array = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const Vector3i &position: blocks)
            JS_SetPropertyUint32(ctx, array, index++, api.makeBlock(level, position.x, position.y, position.z));
        return array;
    }

    void fillExplosion(ScriptApi &api, JSValue event, Level &level, const ServerActor *source,
                       const std::vector<Vector3i> &blocks, JSValue holder, bool settable) {
        JSContext *ctx = api.context();
        JS_SetPropertyStr(ctx, event, "dimension", api.makeDimension(level));
        if (source != nullptr)
            JS_SetPropertyStr(ctx, event, "source", api.makeActor(*const_cast<ServerActor *>(source)));
        JS_SetPropertyStr(ctx, holder, "blocks", blockArray(api, level, blocks));
        JS_SetPropertyStr(ctx, event, "getImpactedBlocks", JS_NewCFunctionData(ctx, impactedGet, 0, 0, 1, &holder));
        if (settable)
            JS_SetPropertyStr(ctx, event, "setImpactedBlocks", JS_NewCFunctionData(ctx, impactedSet, 1, 0, 1, &holder));
    }
}

bool ScriptEngine::hasSubscribers(const char *event) const {
    for (const std::unique_ptr<ScriptApi> &api: mApis) {
        if (api->hasSubscribers(event))
            return true;
    }
    return false;
}

bool ScriptEngine::beforeExplosion(Level &level, const ServerActor *source, std::vector<Vector3i> &blocks) {
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->hasSubscribers("before.explosion"))
            continue;
        _arm();
        JSContext *ctx = api->context();
        JSValue event = api->makeEvent("WorldBeforeEvents.explosion");
        JSValue holder = JS_NewObject(ctx);
        fillExplosion(*api, event, level, source, blocks, holder, true);
        JS_SetPropertyStr(ctx, event, "cancel", JS_FALSE);
        cancelled = api->emit("before.explosion", event) || cancelled;

        // the blocks the subscribers left, the order they gave
        JSValue chosen = JS_GetPropertyStr(ctx, holder, "blocks");
        uint32_t length = 0;
        JSValue lengthValue = JS_GetPropertyStr(ctx, chosen, "length");
        JS_ToUint32(ctx, &length, lengthValue);
        JS_FreeValue(ctx, lengthValue);
        std::vector<Vector3i> kept;
        for (uint32_t index = 0; index < length; ++index) {
            JSValue block = JS_GetPropertyUint32(ctx, chosen, index);
            const ScriptBlockRef *ref = api->native<ScriptBlockRef>(block);
            if (ref != nullptr && ref->mWorldId == level.getWorldId() && ref->mDimension == level.getDimensionType())
                kept.emplace_back(ref->mX, ref->mY, ref->mZ);
            JS_FreeValue(ctx, block);
        }
        JS_FreeValue(ctx, chosen);
        JS_FreeValue(ctx, holder);
        blocks = kept;
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::onExplosion(Level &level, const ServerActor *source, const std::vector<Vector3i> &blocks) {
    _emit("after.explosion", "WorldAfterEvents.explosion", false, [&](ScriptApi &api, JSValue event) {
        JSValue holder = JS_NewObject(api.context());
        fillExplosion(api, event, level, source, blocks, holder, false);
        JS_FreeValue(api.context(), holder);
    });
}

void ScriptEngine::onBlockExplode(Level &level, const Vector3i &position, const BlockState &exploded,
                                  const ServerActor *source) {
    _emit("after.blockExplode", "WorldAfterEvents.blockExplode", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "explodedBlockPermutation", api.makePermutation(exploded));
        if (source != nullptr)
            JS_SetPropertyStr(ctx, event, "source", api.makeActor(*const_cast<ServerActor *>(source)));
    });
}

void ScriptEngine::onPistonActivate(Level &level, const Vector3i &position, bool expanding) {
    _emit("after.pistonActivate", "WorldAfterEvents.pistonActivate", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "isExpanding", JS_NewBool(ctx, expanding));
        JS_SetPropertyStr(ctx, event, "piston", api.makeBlockComponent(level, position, "minecraft:piston"));
    });
}

void ScriptEngine::onButtonPush(Level &level, const Vector3i &position, Actor *source) {
    _emit("after.buttonPush", "WorldAfterEvents.buttonPush", false, [&](ScriptApi &api, JSValue event) {
        api.fillBlockEvent(event, level, position);
        if (source != nullptr)
            JS_SetPropertyStr(api.context(), event, "source", api.makeEntity(*source));
    });
}

void ScriptEngine::onLeverAction(Level &level, const Vector3i &position, bool powered, ServerPlayer &player) {
    _emit("after.leverAction", "WorldAfterEvents.leverAction", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "isPowered", JS_NewBool(ctx, powered));
        JS_SetPropertyStr(ctx, event, "player", api.makePlayer(player));
    });
}

void ScriptEngine::onPressurePlate(Level &level, const Vector3i &position, int32_t previousPower, int32_t power,
                                   Actor *source) {
    const bool push = previousPower == 0 && power > 0;
    if (!push && !(previousPower > 0 && power == 0))
        return;
    const char *key = push ? "after.pressurePlatePush" : "after.pressurePlatePop";
    const char *signal = push ? "WorldAfterEvents.pressurePlatePush" : "WorldAfterEvents.pressurePlatePop";
    _emit(key, signal, false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "previousRedstonePower", JS_NewInt32(ctx, previousPower));
        JS_SetPropertyStr(ctx, event, "redstonePower", JS_NewInt32(ctx, power));
        if (push && source != nullptr)
            JS_SetPropertyStr(ctx, event, "source", api.makeEntity(*source));
    });
}

void ScriptEngine::onTripWireTrip(Level &level, const Vector3i &position, bool powered,
                                  const std::vector<Actor *> &sources) {
    _emit("after.tripWireTrip", "WorldAfterEvents.tripWireTrip", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "isPowered", JS_NewBool(ctx, powered));
        JSValue list = JS_NewArray(ctx);
        uint32_t index = 0;
        for (Actor *source: sources)
            JS_SetPropertyUint32(ctx, list, index++, api.makeEntity(*source));
        JS_SetPropertyStr(ctx, event, "sources", list);
    });
}

void ScriptEngine::onTargetBlockHit(Level &level, const Vector3i &position, const Vector3f &hitVector,
                                    int32_t previousPower, int32_t power, Actor *source) {
    _emit("after.targetBlockHit", "WorldAfterEvents.targetBlockHit", false, [&](ScriptApi &api, JSValue event) {
        JSContext *ctx = api.context();
        api.fillBlockEvent(event, level, position);
        JS_SetPropertyStr(ctx, event, "hitVector", vector3(ctx, hitVector.x, hitVector.y, hitVector.z));
        JS_SetPropertyStr(ctx, event, "previousRedstonePower", JS_NewInt32(ctx, previousPower));
        JS_SetPropertyStr(ctx, event, "redstonePower", JS_NewInt32(ctx, power));
        if (source != nullptr)
            JS_SetPropertyStr(ctx, event, "source", api.makeEntity(*source));
    });
}

bool ScriptEngine::holdPlayerJoin(ServerPlayer &player, std::function<void()> done) {
    if (mHost == nullptr)
        return false;
    bool subscribed = false;
    for (std::unique_ptr<ScriptApi> &api: mApis)
        subscribed = api->hasJoinSubscribers() || subscribed;
    if (!subscribed)
        return false;
    // a paused world lets the join through untouched
    if (mHost->isSimulationPaused()) {
        LOG_ERROR(LogAreaID::Script, "Joins cannot be processed by scripting when the world is paused. Disable pause "
                                     "when using AsyncPlayerJoinBeforeEvent.");
        return false;
    }

    const uint32_t token = mNextJoinToken++;
    PendingJoin &join = mPendingJoins[token];
    join.mId = player.getNetworkIdentifier();
    join.mPlayer = &player;
    join.mDone = std::move(done);
    // counted before the first emit: a callback that settles at once must not finish the join early
    join.mOutstanding = 1;
    // the playfab id of the identity component, what Player.persistentId reads too
    // a subscriber may refuse the player while it is called: the player is erased, keep copies
    const std::string persistentId = player.getPlayFabId();
    const std::string name = player.getName();
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        _arm();
        const bool emitted = api->emitPlayerJoin(token, name, persistentId);
        auto pending = mPendingJoins.find(token);
        if (pending != mPendingJoins.end() && emitted)
            pending->second.mOutstanding++;
        _pumpJobs();
        if (mPendingJoins.find(token) == mPendingJoins.end())
            return true;
    }
    const auto pending = mPendingJoins.find(token);
    if (pending->second.mOutstanding == 1) {
        mPendingJoins.erase(pending);
        return false;
    }
    settleJoin(token, false);
    return true;
}

bool ScriptEngine::isHoldingJoin(const NetworkIdentifier &id) const {
    for (const auto &entry: mPendingJoins) {
        if (entry.second.mId == id)
            return true;
    }
    return false;
}

void ScriptEngine::forgetPlayerJoins(const NetworkIdentifier &id) {
    for (auto it = mPendingJoins.begin(); it != mPendingJoins.end();) {
        if (it->second.mId == id)
            it = mPendingJoins.erase(it);
        else
            ++it;
    }
}

bool ScriptEngine::isJoinPending(uint32_t token) const {
    const auto it = mPendingJoins.find(token);
    if (it == mPendingJoins.end() || it->second.mRefused || mHost == nullptr)
        return false;
    const auto player = mHost->getPlayers().find(it->second.mId);
    return player != mHost->getPlayers().end() && &player->second == it->second.mPlayer
           && player->second.getLoginState() < ServerPlayer::LoginState::LoggedIn;
}

void ScriptEngine::_refuseJoin(PendingJoin &join, const std::string &reason) {
    join.mRefused = true;
    if (mHost->getPlayers().find(join.mId) == mHost->getPlayers().end())
        return;
    mHost->_disconnect(join.mId, DisconnectReason::NotAllowed,
                       reason.empty() ? std::string("disconnectionScreen.noReason") : reason);
    mHost->erasePlayer(join.mId);
}

bool ScriptEngine::decideJoin(uint32_t token, bool refuse, const std::string &reason) {
    if (!isJoinPending(token))
        return false;
    if (refuse) {
        // the other packs' promises no longer matter
        _refuseJoin(mPendingJoins[token], reason);
        mPendingJoins.erase(token);
    }
    return true;
}

void ScriptEngine::settleJoin(uint32_t token, bool rejected) {
    const auto it = mPendingJoins.find(token);
    if (it == mPendingJoins.end())
        return;
    PendingJoin &join = it->second;
    if (rejected) {
        if (isJoinPending(token))
            _refuseJoin(join, std::string());
        mPendingJoins.erase(it);
        return;
    }
    if (--join.mOutstanding > 0)
        return;

    const bool proceed = isJoinPending(token);
    std::function<void()> done = std::move(join.mDone);
    mPendingJoins.erase(it);
    if (proceed && done)
        done();
}

bool ScriptEngine::beforePacketReceive(const NetworkIdentifier &id, MinecraftPacketIds packetId, size_t size) {
    const char *name = ScriptNetBinding::packetName(packetId);
    if (name == nullptr || mHost == nullptr)
        return false;
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->wantsPacketReceive())
            continue;
        const auto player = mHost->getPlayers().find(id);
        _arm();
        cancelled = api->emitPacketReceive(name, size, player == mHost->getPlayers().end() ? nullptr : &player->second)
                    || cancelled;
        _pumpJobs();
    }
    return cancelled;
}

bool ScriptEngine::beforePacketSend(const std::vector<NetworkIdentifier> &recipients, MinecraftPacketIds packetId) {
    const char *name = ScriptNetBinding::packetName(packetId);
    if (name == nullptr || mHost == nullptr)
        return false;
    std::vector<ServerPlayer *> players;
    players.reserve(recipients.size());
    for (const NetworkIdentifier &id: recipients) {
        const auto player = mHost->getPlayers().find(id);
        players.push_back(player == mHost->getPlayers().end() ? nullptr : &player->second);
    }
    bool cancelled = false;
    for (std::unique_ptr<ScriptApi> &api: mApis) {
        if (!api->wantsPacketSend())
            continue;
        _arm();
        cancelled = api->emitPacketSend(name, players) || cancelled;
        _pumpJobs();
    }
    return cancelled;
}

void ScriptEngine::updatePacketHooks() {
    if (mHost == nullptr || !mHost->isTransportReady())
        return;
    bool wanted = false;
    for (const std::unique_ptr<ScriptApi> &api: mApis)
        wanted = wanted || api->wantsPacketSend();
    if (!wanted) {
        mHost->getNetworkHandler().setSendHook(nullptr);
        return;
    }
    mHost->getNetworkHandler().setSendHook(
            [this](const std::vector<NetworkIdentifier> &recipients, MinecraftPacketIds packetId) {
                return !beforePacketSend(recipients, packetId);
            });
}

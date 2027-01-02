#include "Falcon/Plugin/PluginManager.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Event/EventBus.h"
#include "Network/PacketMiddlewares.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Localization.h"
#include "Server/PropertiesSettings.h"
#include "Server/Commands/CommandMap.h"
#include "Server/MessageChannels.h"
#include "Falcon/Plugin/InternalPluginLoader.h"
#include "Falcon/Plugin/JvmHost.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginBusEvents.h"
#include "Falcon/Plugin/PluginCommand.h"
#include "Falcon/Plugin/PluginContainers.h"
#include "Falcon/Plugin/PluginContentRegistry.h"
#include "Falcon/Plugin/PluginGenerators.h"
#include "Falcon/Plugin/PluginPackets.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Falcon/Plugin/WasmHost.h"
#include "Resources/ResourcePackManager.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <thread>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
    // atomic: read by plugin threads calling the ANY_THREAD api while the manager can be destroyed
    std::atomic<PluginManager *> gInstance = nullptr;

    // the last id the api defines; raise it with every new event type
    constexpr FalconEventType LAST_EVENT_TYPE = FALCON_EVENT_PLAYER_DATA_PREPARE;

    // a second wait after stopPlugin timed out: most stuck jobs finish here, without detaining the plugin
    constexpr std::chrono::seconds STUCK_JOB_GRACE{10};

    // intentionally leaked: a plugin whose teardown was abandoned with a job still running stays alive
    // here, so the detached worker's pointers into it (callbacks, name, userdata) remain valid forever
    std::vector<std::unique_ptr<LoadedPlugin>> &detainedPlugins() {
        static auto *detained = new std::vector<std::unique_ptr<LoadedPlugin>>();
        return *detained;
    }

    // CUSTOM goes through subscribeCustom; 109, 114 and 115 were never assigned
    bool isSubscribable(FalconEventType type) {
        return type >= FALCON_EVENT_PLAYER_JOIN && type <= LAST_EVENT_TYPE && type != FALCON_EVENT_CUSTOM
               && type != 109 && type != 114 && type != 115;
    }

    std::string toLower(std::string value) {
        for (char &character: value) {
            if (character >= 'A' && character <= 'Z')
                character = (char) (character - 'A' + 'a');
        }
        return value;
    }
}

PluginManager::PluginManager(ServerNetworkHandler &owner) : mOwner(owner) {
    gInstance.store(this, std::memory_order_release);
    PluginApiGuard::markMainThread();
    _hookEventBus();
    mPermissions = std::make_unique<PluginPermissions>();
}

PluginManager::~PluginManager() {
    if (mOwner.isTransportReady())
        mOwner.getNetworkHandler().setOutboundFilter(nullptr);

    EventBus &bus = mOwner.getEventBus();
    bus.before().mPlayerJoinMessage.unsubscribe(mJoinHook);
    bus.before().mPlayerLeaveMessage.unsubscribe(mQuitHook);
    bus.before().mChatSend.unsubscribe(mChatHook);

    disableAll();
    mScheduler.shutdown();
    mSubscriptions.clear();
    _unhookBusEvents();
    // a wasm plugin that never got enabled was not disabled either
    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins) {
        if (PluginGenerators::getInstance().close(*plugin))
            PluginGenerators::getInstance().removePlugin(*plugin);
        else
            _detain(*plugin);
    }
    _purgeDetained();
    mPlugins.clear();
    mRetired.clear();
    if (gInstance.load(std::memory_order_acquire) == this)
        gInstance.store(nullptr, std::memory_order_release);
}

PluginManager &PluginManager::getInstance() {
    return *gInstance.load(std::memory_order_acquire);
}

PluginManager *PluginManager::findWithSubscribers(FalconEventType type) {
    PluginManager *instance = gInstance.load(std::memory_order_acquire);
    return instance != nullptr && instance->hasSubscribers(type) ? instance : nullptr;
}

LoadedPlugin *PluginManager::fromHandle(FalconPlugin *plugin) {
    return reinterpret_cast<LoadedPlugin *>(plugin);
}

FalconPlugin *PluginManager::toHandle(LoadedPlugin &plugin) {
    return reinterpret_cast<FalconPlugin *>(&plugin);
}

void PluginManager::loadAll(const std::string &directory) {
    namespace fs = std::filesystem;

    std::error_code errorCode;
    fs::create_directories(directory, errorCode);

    std::unordered_set<std::string> names;
    for (const fs::directory_entry &entry: fs::directory_iterator(directory, errorCode)) {
        if (!entry.is_directory())
            continue;

        const fs::path manifest = entry.path() / "plugin.json";
        if (!fs::exists(manifest))
            continue;

        auto plugin = std::make_unique<LoadedPlugin>();
        std::string error;
        if (!PluginDescription::load(manifest.string(), plugin->mDescription, error)) {
            LOG_ERROR(LogAreaID::Server, "Could not load plugin in %s: %s", entry.path().string().c_str(),
                      error.c_str());
            continue;
        }

        const PluginDescription &description = plugin->mDescription;
        if (!names.insert(toLower(description.mName)).second) {
            LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: another plugin has the same name",
                      description.mName.c_str());
            continue;
        }

        const bool native = description.mRuntime == "native";
        if (native && !description.isApiSupported()) {
            LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: it needs API %s, the server provides %s",
                      description.mName.c_str(), description.apiVersionText().c_str(),
                      PluginDescription::serverApiVersionText().c_str());
            continue;
        }

        if (description.mRuntime == "dotnet") {
            LOG_ERROR(LogAreaID::Server,
                      "Could not load plugin %s: .NET plugins are no longer supported, it should move to a native, "
                      "Java or Wasm plugin",
                      description.mName.c_str());
            continue;
        }

        if (!native && description.mRuntime != "internal" && description.mRuntime != "java"
            && description.mRuntime != "wasm") {
            LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: the %s runtime is not supported yet",
                      description.mName.c_str(), description.mRuntime.c_str());
            continue;
        }

        plugin->mDirectory = entry.path().string();
        plugin->mDataFolder = (entry.path() / "data").string();
        fs::create_directories(plugin->mDataFolder, errorCode);
        mPlugins.push_back(std::move(plugin));
    }

    _sortByDependencies();

    std::vector<std::unique_ptr<LoadedPlugin>> loaded;
    std::unordered_set<std::string> loadedNames;
    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins) {
        bool dependenciesLoaded = true;
        for (const std::string &dependency: plugin->mDescription.mDepend) {
            if (loadedNames.count(toLower(dependency)) == 0) {
                LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: dependency %s failed to load",
                          plugin->mDescription.mName.c_str(), dependency.c_str());
                dependenciesLoaded = false;
            }
        }

        const bool internal = plugin->mDescription.mRuntime == "internal";
        if (!dependenciesLoaded)
            continue;
        bool accepted;
        if (plugin->mDescription.mRuntime == "java")
            accepted = JvmHost::load(*plugin);
        else if (plugin->mDescription.mRuntime == "wasm")
            accepted = WasmHost::load(*plugin);
        else
            accepted = internal ? InternalPluginLoader::load(*plugin, mOwner) : _loadNative(*plugin);
        // its code may have registered listeners, tasks or commands before refusing
        if (!accepted) {
            _retire(std::move(plugin));
            continue;
        }

        loadedNames.insert(toLower(plugin->mDescription.mName));
        loaded.push_back(std::move(plugin));
    }
    mPlugins.swap(loaded);

    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins) {
        const fs::path resourcePack = fs::path(plugin->mDirectory) / "resource_pack";
        for (const char *misplaced: {"resource_packs", "resource_pack.zip", "resource_pack.mcpack"}) {
            if (fs::exists(fs::path(plugin->mDirectory) / misplaced, errorCode))
                LOG_WARN(LogAreaID::Resource, "Plugin %s: %s is not read, resource packs go in its resource_pack folder",
                         plugin->mDescription.mName.c_str(), misplaced);
        }
        mOwner.getResourcePacks().loadPluginFolder(resourcePack.string(), plugin->mDescription.mName,
                                                  mOwner.getProperties().getPluginResourcePacksRequired());
    }

    for (auto it = mPlugins.begin(); it != mPlugins.end();) {
        LoadedPlugin &plugin = **it;
        if (plugin.mCallbacks.onLoad == nullptr) {
            ++it;
            continue;
        }

        bool failed = false;
        try {
            const PluginApiGuard::CallScope scope(&plugin);
            plugin.mCallbacks.onLoad(plugin.mCallbacks.userData);
        } catch (...) {
            LOG_ERROR(LogAreaID::Server, "[%s] onLoad threw an exception: the plugin is not loaded",
                      plugin.mDescription.mName.c_str());
            failed = true;
        }
        if (!failed) {
            ++it;
            continue;
        }
        std::unique_ptr<LoadedPlugin> owned = std::move(*it);
        it = mPlugins.erase(it);
        _retire(std::move(owned));
    }

    InternalPluginLoader::refresh();
    // after the loads: mPlugins held null slots until the swap above, so no purge could run earlier
    _purgeDetained();
}

bool PluginManager::_loadNative(LoadedPlugin &plugin) {
    const std::string &name = plugin.mDescription.mName;
    const std::string path =
            (std::filesystem::path(plugin.mDirectory) / NativeLibrary::fileName(plugin.mDescription.mMain)).string();

    plugin.mLibrary = std::make_unique<NativeLibrary>();
    std::string error;
    if (!plugin.mLibrary->open(path, error)) {
        LOG_ERROR(LogAreaID::Server, "Could not load plugin %s from %s: %s", name.c_str(), path.c_str(), error.c_str());
        return false;
    }

    const auto entry = reinterpret_cast<FalconPluginEntry>(plugin.mLibrary->symbol(FALCON_PLUGIN_ENTRY_NAME));
    if (entry == nullptr) {
        LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: %s is not exported", name.c_str(),
                  FALCON_PLUGIN_ENTRY_NAME);
        return false;
    }

    const auto &api = PluginServerApi::get();
    try {
        const PluginApiGuard::CallScope scope(&plugin);
        if (entry(&api, toHandle(plugin), &plugin.mCallbacks) == 0) {
            LOG_ERROR(LogAreaID::Server,
                      "Could not load plugin %s: %s returned 0 before onLoad. "
                      "plugin.json declares API %s, server provides API %s (%u bytes). "
                      "Check the plugin's startup logs and the PluginAPI headers used to build it.",
                      name.c_str(), FALCON_PLUGIN_ENTRY_NAME, plugin.mDescription.apiVersionText().c_str(),
                      PluginDescription::serverApiVersionText().c_str(), (unsigned) api.size);
            return false;
        }
    } catch (const std::exception &exception) {
        LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: %s threw an exception: %s", name.c_str(),
                  FALCON_PLUGIN_ENTRY_NAME, exception.what());
        return false;
    } catch (...) {
        LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: %s threw an unknown exception", name.c_str(),
                  FALCON_PLUGIN_ENTRY_NAME);
        return false;
    }

    LOG_INFO(LogAreaID::Server, "Loaded plugin %s %s", name.c_str(), plugin.mDescription.mVersion.c_str());
    return true;
}

void PluginManager::_sortByDependencies() {
    std::unordered_map<std::string, LoadedPlugin *> byName;
    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins)
        byName[toLower(plugin->mDescription.mName)] = plugin.get();

    struct Edge {
        LoadedPlugin *mPlugin;
        bool mHard;
    };

    std::unordered_map<LoadedPlugin *, std::vector<Edge>> before;
    std::unordered_set<LoadedPlugin *> rejected;
    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins) {
        const PluginDescription &description = plugin->mDescription;

        for (const std::string &dependency: description.mDepend) {
            const auto it = byName.find(toLower(dependency));
            if (it == byName.end()) {
                LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: missing dependency %s",
                          description.mName.c_str(), dependency.c_str());
                rejected.insert(plugin.get());
                continue;
            }
            before[plugin.get()].push_back(Edge{it->second, true});
        }

        for (const std::string &dependency: description.mSoftDepend) {
            const auto it = byName.find(toLower(dependency));
            if (it != byName.end())
                before[plugin.get()].push_back(Edge{it->second, false});
        }

        for (const std::string &dependent: description.mLoadBefore) {
            const auto it = byName.find(toLower(dependent));
            if (it != byName.end())
                before[it->second].push_back(Edge{plugin.get(), false});
        }
    }

    std::vector<std::unique_ptr<LoadedPlugin>> sorted;
    std::unordered_set<LoadedPlugin *> placed;
    std::unordered_set<LoadedPlugin *> visiting;

    std::function<bool(LoadedPlugin *)> visit = [&](LoadedPlugin *plugin) {
        if (placed.count(plugin) != 0)
            return true;
        if (rejected.count(plugin) != 0)
            return false;

        visiting.insert(plugin);
        for (const Edge &edge: before[plugin]) {
            const char *name = plugin->mDescription.mName.c_str();
            const char *dependencyName = edge.mPlugin->mDescription.mName.c_str();

            if (visiting.count(edge.mPlugin) != 0) {
                if (!edge.mHard)
                    continue;

                LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: circular dependency on %s", name,
                          dependencyName);
                rejected.insert(plugin);
                visiting.erase(plugin);
                return false;
            }

            if (!visit(edge.mPlugin) && edge.mHard) {
                LOG_ERROR(LogAreaID::Server, "Could not load plugin %s: dependency %s failed", name, dependencyName);
                rejected.insert(plugin);
                visiting.erase(plugin);
                return false;
            }
        }

        visiting.erase(plugin);
        placed.insert(plugin);
        for (std::unique_ptr<LoadedPlugin> &owned: mPlugins) {
            if (owned.get() == plugin)
                sorted.push_back(std::move(owned));
        }
        return true;
    };

    for (size_t index = 0; index < mPlugins.size(); index++) {
        LoadedPlugin *plugin = mPlugins[index].get();
        if (plugin != nullptr)
            visit(plugin);
    }

    mPlugins.swap(sorted);
}

void PluginManager::enableAll() {
    for (std::unique_ptr<LoadedPlugin> &plugin: mPlugins) {
        if (plugin->mStopped || plugin->mEnabled)
            continue;
        const std::string &name = plugin->mDescription.mName;

        bool dependenciesReady = true;
        for (const std::string &dependency: plugin->mDescription.mDepend) {
            const auto it = std::find_if(mPlugins.begin(), mPlugins.end(),
                                         [&](const std::unique_ptr<LoadedPlugin> &other) {
                                             return toLower(other->mDescription.mName) == toLower(dependency);
                                         });
            if (it == mPlugins.end() || !(*it)->mEnabled)
                dependenciesReady = false;
        }
        if (!dependenciesReady) {
            LOG_ERROR(LogAreaID::Server, "Could not enable plugin %s: a dependency is not enabled", name.c_str());
            if (plugin->mDescription.mRuntime != "wasm")
                _disable(*plugin);
            continue;
        }

        plugin->mEnabled = true;
        bool enabled = false;
        try {
            const PluginApiGuard::CallScope scope(plugin.get());
            const FalconPluginCallbacks &callbacks = plugin->mCallbacks;
            enabled = callbacks.onEnable == nullptr || callbacks.onEnable(callbacks.userData) != 0;
        } catch (...) {
            enabled = false;
        }

        // onDisable still runs: it releases what onEnable set up before it failed
        if (!enabled) {
            LOG_ERROR(LogAreaID::Server, "Could not enable plugin %s", name.c_str());
            _disable(*plugin);
            continue;
        }

        LOG_INFO(LogAreaID::Server, "Enabled plugin %s %s", name.c_str(), plugin->mDescription.mVersion.c_str());
        _dispatchPluginState(FALCON_EVENT_PLUGIN_ENABLE, *plugin);
    }
    _purgeDetained();
}

void PluginManager::dispatchServerState(FalconEventType type) {
    PluginEvent event;
    event.mType = type;
    dispatch(event);
}

void PluginManager::_dispatchPluginState(FalconEventType type, LoadedPlugin &plugin) {
    PluginEvent event;
    event.mType = type;
    event.mSubjectPlugin = &plugin;
    event.mCause = plugin.mDescription.mName;
    event.mCustomData = plugin.mDescription.mVersion;
    dispatch(event);
}

void PluginManager::disableAll() {
    for (auto it = mPlugins.rbegin(); it != mPlugins.rend(); ++it) {
        if ((*it)->mEnabled || (*it)->mDescription.mRuntime != "wasm")
            _disable(**it);
    }
    _purgeDetained();
}

void PluginManager::_disable(LoadedPlugin &plugin) {
    if (plugin.mStopped)
        return;
    const bool wasEnabled = plugin.mEnabled;

    // before onDisable: it may release what the close callbacks and the completions use
    _closeWindows(plugin);
    const bool jobsSettled = mScheduler.stopPlugin(plugin, wasEnabled);
    // after the completions: they may still answer
    mOwner.getMiddlewares().removeOwner(&plugin);
    const bool generatorsSettled = PluginGenerators::getInstance().close(plugin);
    plugin.mEnabled = false;
    if (!generatorsSettled || (!jobsSettled && !_awaitStuckJobs(plugin))) {
        _detain(plugin);
        return;
    }

    // the internal sdk also uses its callback to remove subscriptions made before activation
    if ((wasEnabled || plugin.mDescription.mRuntime == "internal") && plugin.mCallbacks.onDisable != nullptr) {
        try {
            const PluginApiGuard::CallScope scope(&plugin);
            plugin.mCallbacks.onDisable(plugin.mCallbacks.userData);
        } catch (...) {
            LOG_ERROR(LogAreaID::Server, "[%s] onDisable threw an exception", plugin.mDescription.mName.c_str());
        }
    }
    _release(plugin);
    // the other plugins hear about it once this one's listeners are gone
    if (wasEnabled)
        _dispatchPluginState(FALCON_EVENT_PLUGIN_DISABLE, plugin);
}

void PluginManager::_closeWindows(LoadedPlugin &plugin) {
    const std::vector<uint64_t> windows(plugin.mWindowPlayers.begin(), plugin.mWindowPlayers.end());
    for (uint64_t id: windows) {
        if (!plugin.mWindowPlayers.contains(id))
            continue;
        if (ServerPlayer *player = MobActor::findPlayer(mOwner, id)) {
            auto &inventories = player->getInventoryManager();
            if (inventories.getPluginWindow(inventories.getContainerWindowId()) != nullptr)
                inventories.onCurrentWindowRemove();
        }
    }
    plugin.mWindowPlayers.clear();
    PluginContainers::getInstance().closeScreens(plugin);
}

void PluginManager::_release(LoadedPlugin &plugin) {
    // tasks onDisable scheduled, or everything of a load that failed
    const bool jobsSettled = mScheduler.stopPlugin(plugin, false);
    mOwner.getMiddlewares().removeOwner(&plugin);
    const bool generatorsSettled = PluginGenerators::getInstance().close(plugin);
    if (!generatorsSettled || (!jobsSettled && !_awaitStuckJobs(plugin))) {
        _detain(plugin);
        return;
    }
    PluginGenerators::getInstance().removePlugin(plugin);
    _closeWindows(plugin);
    PluginContainers::getInstance().removePlugin(plugin);

    for (const std::string &command: plugin.mCommands)
        mOwner.getCommands().unregisterCommand(command);
    plugin.mCommands.clear();
    _removeSubscriptions([&plugin](const Subscription &entry) { return entry.mPlugin == &plugin; });
    _updateSubscribedTypes();
    mPermissions->clearPlugin(plugin);
    mOwner.getChannels().clearPlugin(plugin);
    Localization::getInstance().unregisterSource(plugin.mTranslationSource);
    mServices.removePlugin(plugin);
    mOwner.getResourcePacks().replacePluginPacks(plugin.mDescription.mName, {}, false);
    PluginContentRegistry::getInstance().removePlugin(plugin);
    PluginServerApi::releasePlugin(plugin);

    if (plugin.mDescription.mRuntime == "internal")
        InternalPluginLoader::unload(plugin);
    else if (plugin.mDescription.mRuntime == "java")
        JvmHost::release(plugin);
    plugin.mStopped = true;
}

void PluginManager::_retire(std::unique_ptr<LoadedPlugin> plugin) {
    _release(*plugin);
    mRetired.push_back(std::move(plugin));
}

// true once no job of the plugin runs inside its own code any more
bool PluginManager::_awaitStuckJobs(LoadedPlugin &plugin) {
    if (plugin.mRunningJobs.load(std::memory_order_acquire) == 0)
        return true;

    const auto deadline = std::chrono::steady_clock::now() + STUCK_JOB_GRACE;
    while (plugin.mRunningJobs.load(std::memory_order_acquire) != 0) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

// a job outlived both waits: the plugin keeps its code, callbacks and userdata alive for the worker
// instead of being torn down under it; it is never enabled again and never destroyed
void PluginManager::_detain(LoadedPlugin &plugin) {
    plugin.mEnabled = false;
    plugin.mStopping = true;
    plugin.mStopped = true;
    plugin.mDetained = true;
    LOG_ERROR(LogAreaID::Server,
              "[%s] An asynchronous task or a world generator never finished: the plugin is kept loaded until the "
              "server exits",
              plugin.mDescription.mName.c_str());
}

void PluginManager::_purgeDetained() {
    auto &detained = detainedPlugins();
    for (auto it = mPlugins.begin(); it != mPlugins.end();) {
        if ((**it).mDetained.load(std::memory_order_acquire)) {
            detained.push_back(std::move(*it));
            it = mPlugins.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = mRetired.begin(); it != mRetired.end();) {
        if ((**it).mDetained.load(std::memory_order_acquire)) {
            detained.push_back(std::move(*it));
            it = mRetired.erase(it);
        } else {
            ++it;
        }
    }
}

void PluginManager::_updateSubscribedTypes() {
    std::bitset<MAX_EVENT_TYPES> types;
    for (const auto &[type, list]: mSubscriptions) {
        if (type < MAX_EVENT_TYPES && !list->empty())
            types.set(type);
    }
    mSubscribedTypes = types;
    _updateBusHooks();

    if (!mOwner.isTransportReady())
        return;

    if (!hasSubscribers(FALCON_EVENT_DATA_PACKET_SEND)) {
        mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        return;
    }

    // a send from another thread goes out untouched: plugin handlers run on the main thread only
    mOwner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &id, std::string &data) {
        if (!PluginApiGuard::onMainThread())
            return true;
        bool rewritten = false;
        if (!PluginPackets::onSend(*this, id, data, &rewritten))
            return false;
        PluginPackets::followBlocks(mOwner, id, data, rewritten);
        return true;
    });
}

void PluginManager::tick() {
    PluginApiGuard::markMainThread();
    PluginApiHelpers::releaseHeld();
    mScheduler.tick();
}

uint64_t PluginManager::subscribe(LoadedPlugin &plugin, FalconEventType type, FalconEventPriority priority,
                                  bool ignoreCancelled, FalconEventHandler handler, void *userData) {
    if (handler == nullptr)
        return 0;
    if (!isSubscribable(type)) {
        LOG_ERROR(LogAreaID::Server, "[%s] Could not subscribe: %u is not an event type",
                  plugin.mDescription.mName.c_str(), type);
        return 0;
    }
    if (priority > FALCON_PRIORITY_MONITOR) {
        LOG_ERROR(LogAreaID::Server, "[%s] Could not subscribe: %u is not a priority",
                  plugin.mDescription.mName.c_str(), priority);
        return 0;
    }

    return _insertSubscription(Subscription{0, &plugin, type, priority, ignoreCancelled, handler, userData, ""});
}

uint64_t PluginManager::subscribeCustom(LoadedPlugin &plugin, const std::string &name, FalconEventPriority priority,
                                        bool ignoreCancelled, FalconEventHandler handler, void *userData) {
    if (handler == nullptr || name.empty())
        return 0;
    if (priority > FALCON_PRIORITY_MONITOR) {
        LOG_ERROR(LogAreaID::Server, "[%s] Could not subscribe: %u is not a priority",
                  plugin.mDescription.mName.c_str(), priority);
        return 0;
    }

    return _insertSubscription(
            Subscription{0, &plugin, FALCON_EVENT_CUSTOM, priority, ignoreCancelled, handler, userData, name});
}

uint64_t PluginManager::_insertSubscription(Subscription subscription) {
    subscription.mId = mNextSubscriptionId++;
    const FalconEventType type = subscription.mType;
    auto list = std::make_shared<SubscriptionList>();
    if (const auto found = mSubscriptions.find(type); found != mSubscriptions.end())
        *list = *found->second;
    auto entry = std::make_shared<Subscription>(std::move(subscription));
    const auto position = std::upper_bound(list->begin(), list->end(), entry,
                                           [](const std::shared_ptr<Subscription> &left,
                                              const std::shared_ptr<Subscription> &right) {
                                               return left->mPriority < right->mPriority;
                                           });
    list->insert(position, entry);
    mSubscriptions[type] = std::move(list);
    _updateSubscribedTypes();
    return entry->mId;
}

void PluginManager::_removeSubscriptions(const std::function<bool(const Subscription &)> &matches) {
    for (auto it = mSubscriptions.begin(); it != mSubscriptions.end();) {
        const SubscriptionList &current = *it->second;
        if (std::none_of(current.begin(), current.end(),
                         [&matches](const std::shared_ptr<Subscription> &entry) { return matches(*entry); })) {
            ++it;
            continue;
        }

        auto kept = std::make_shared<SubscriptionList>();
        for (const std::shared_ptr<Subscription> &entry: current) {
            if (matches(*entry))
                entry->mActive = false;
            else
                kept->push_back(entry);
        }
        if (kept->empty()) {
            it = mSubscriptions.erase(it);
        } else {
            it->second = std::move(kept);
            ++it;
        }
    }
}

bool PluginManager::unsubscribe(uint64_t id, const LoadedPlugin *caller) {
    for (const auto &[type, list]: mSubscriptions) {
        const auto found = std::find_if(list->begin(), list->end(),
                                        [id](const std::shared_ptr<Subscription> &entry) { return entry->mId == id; });
        if (found == list->end())
            continue;
        if (caller != nullptr && (*found)->mPlugin != caller)
            return false;
        _removeSubscriptions([id](const Subscription &entry) { return entry.mId == id; });
        _updateSubscribedTypes();
        return true;
    }
    return true;
}

bool PluginManager::registerCommand(LoadedPlugin &plugin, const FalconCommandDescriptor &descriptor) {
    if (descriptor.name == nullptr || descriptor.handler == nullptr)
        return false;

    std::string name = toLower(descriptor.name);
    if (name.empty() || name.find(' ') != std::string::npos)
        return false;

    CommandMap &commands = mOwner.getCommands();
    if (commands.getCommand(name) != nullptr)
        name = toLower(plugin.mDescription.mName) + ":" + name;
    if (commands.getCommand(name) != nullptr)
        return false;

    commands.registerCommand(std::make_shared<PluginCommand>(plugin, name, descriptor));
    plugin.mCommands.push_back(name);
    return true;
}

void PluginManager::dispatch(PluginEvent &event) {
    static constexpr int MAX_DISPATCH_DEPTH = 8;
    thread_local int depth = 0;
    static uint64_t dropped = 0;

    if (!hasSubscribers(event.mType))
        return;
    if (depth >= MAX_DISPATCH_DEPTH) {
        // 1, 2, 4...: a handler that keeps raising events would flood the log
        ++dropped;
        if ((dropped & (dropped - 1)) == 0)
            LOG_WARN(LogAreaID::Server,
                     "An event of type %u was not given to plugins: events raised by event handlers %d deep are "
                     "dropped (%llu so far)",
                     (unsigned) event.mType, MAX_DISPATCH_DEPTH, (unsigned long long) dropped);
        return;
    }
    const auto found = mSubscriptions.find(event.mType);
    if (found == mSubscriptions.end())
        return;

    const std::shared_ptr<const SubscriptionList> snapshot = found->second;
    depth++;
    for (const std::shared_ptr<Subscription> &subscription: *snapshot) {
        if (!subscription->mActive || !subscription->mPlugin->mEnabled || subscription->mPlugin == event.mSubjectPlugin)
            continue;

        if (event.mType == FALCON_EVENT_CUSTOM && subscription->mName != event.mCustomName)
            continue;

        if (subscription->mIgnoreCancelled && event.mCancelled)
            continue;

        try {
            const PluginApiGuard::CallScope scope(subscription->mPlugin);
            const PluginApiGuard::EventScope eventScope(event, subscription->mPriority == FALCON_PRIORITY_MONITOR);
            subscription->mHandler(reinterpret_cast<FalconEvent *>(&event), subscription->mUserData);
        } catch (...) {
            LOG_ERROR(LogAreaID::Server, "[%s] An event handler threw an exception",
                      subscription->mPlugin->mDescription.mName.c_str());
        }
    }

    depth--;
}

void PluginManager::_hookEventBus() {
    EventBus &bus = mOwner.getEventBus();

    // before the join and leave messages go out, so a plugin can replace them
    // last on each signal: plugin listeners, MONITOR included, see what the scripts of the same signal decided
    mJoinHook = bus.before().mPlayerJoinMessage.subscribe([this](PlayerJoinMessageBeforeEvent &source) {
        PluginEvent event;
        event.mType = FALCON_EVENT_PLAYER_JOIN;
        event.mPlayer = &source.mPlayer;
        event.mMessage = &source.mMessage;
        event.mMessageDefault = source.mDefault;
        dispatch(event);
        source.mDefault = event.mMessageDefault;
    }, true);

    mQuitHook = bus.before().mPlayerLeaveMessage.subscribe([this](PlayerLeaveMessageBeforeEvent &source) {
        PluginEvent event;
        event.mType = FALCON_EVENT_PLAYER_QUIT;
        event.mPlayer = &source.mPlayer;
        event.mMessage = &source.mMessage;
        event.mMessageDefault = source.mDefault;
        event.mCause = source.mReason;
        const ServerPlayer *previous = std::exchange(mLeavingPlayer, &source.mPlayer);
        dispatch(event);
        mLeavingPlayer = previous;
        source.mDefault = event.mMessageDefault;
    }, true);

    mChatHook = bus.before().mChatSend.subscribe([this](PlayerChatBeforeEvent &source) {
        // a private message is no chat, what is said in a channel is
        if (source.mTargets != nullptr && source.mChannel.empty())
            return;

        PluginEvent event;
        event.mType = FALCON_EVENT_PLAYER_CHAT;
        event.mCancellable = true;
        event.mCancelled = source.isCancelled();
        event.mPlayer = &source.mSender;
        event.mMessage = &source.mMessage;
        event.mChatChannel = source.mChannel;
        dispatch(event);
        source.setCancelled(event.mCancelled);
    }, true);
}

void PluginManager::_updateBusHooks() {
    EventBus &bus = mOwner.getEventBus();
    PluginBusEvents::hookBrewing(*this, bus);
    PluginBusEvents::hookActor(*this, bus);
    PluginBusEvents::hookLevel(*this, bus);
    PluginBusEvents::hookBlock(*this, bus);
    PluginBusEvents::hookInventory(*this, bus);
    PluginBusEvents::hookServer(*this, bus);
    PluginBusEvents::hookPlayer(*this, bus);
    PluginBusEvents::hookTeleport(*this, bus);
    PluginBusEvents::hookOutcome(*this, bus);
}

void PluginManager::_unhookBusEvents() {
    for (auto &[signal, unhook]: mBusHooks)
        unhook();
    mBusHooks.clear();
}

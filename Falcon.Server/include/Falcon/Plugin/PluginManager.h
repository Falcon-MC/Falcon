#pragma once

#include "Core/Event/EventSignal.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Falcon/Plugin/PluginScheduler.h"
#include "Falcon/Plugin/PluginServices.h"

#include <falcon/falcon_api.h>

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class ServerNetworkHandler;
class ServerPlayer;

class PluginManager {
public:
    static constexpr size_t MAX_EVENT_TYPES = 256;

    explicit PluginManager(ServerNetworkHandler &owner);

    ~PluginManager();

    static PluginManager &getInstance();

    static PluginManager *findWithSubscribers(FalconEventType type);

    static LoadedPlugin *fromHandle(FalconPlugin *plugin);

    static FalconPlugin *toHandle(LoadedPlugin &plugin);

    void loadAll(const std::string &directory);

    void enableAll();

    void disableAll();

    // SERVER_STARTED or SERVER_STOPPING
    void dispatchServerState(FalconEventType type);

    void tick();

    uint64_t subscribe(LoadedPlugin &plugin, FalconEventType type, FalconEventPriority priority, bool ignoreCancelled,
                       FalconEventHandler handler, void *userData);

    uint64_t subscribeCustom(LoadedPlugin &plugin, const std::string &name, FalconEventPriority priority,
                             bool ignoreCancelled, FalconEventHandler handler, void *userData);

    // false when the listener belongs to another plugin than the caller; an unknown id is a no-op
    bool unsubscribe(uint64_t id, const LoadedPlugin *caller = nullptr);

    bool registerCommand(LoadedPlugin &plugin, const FalconCommandDescriptor &descriptor);

    void dispatch(PluginEvent &event);

    ServerNetworkHandler &getOwner() {
        return mOwner;
    }

    PluginScheduler &getScheduler() {
        return mScheduler;
    }

    PluginPermissions &getPermissions() {
        return *mPermissions;
    }

    PluginServices &getServices() {
        return mServices;
    }

    const std::vector<std::unique_ptr<LoadedPlugin>> &getPlugins() const {
        return mPlugins;
    }

    // the player PLAYER_QUIT is dispatched for: already saved, with its ender chest dropped
    const ServerPlayer *getLeavingPlayer() const {
        return mLeavingPlayer;
    }

    bool hasSubscribers(FalconEventType type) const {
        return type < MAX_EVENT_TYPES && mSubscribedTypes.test(type);
    }

    // translates a bus signal into plugin events only while listening: the world skips a signal nobody hooks
    template <typename T, typename Handler>
    void hookBus(bool listening, EventSignal<T> &signal, Handler handler) {
        const auto found = mBusHooks.find(&signal);
        if (listening == (found != mBusHooks.end()))
            return;

        if (!listening) {
            found->second();
            mBusHooks.erase(found);
            return;
        }
        const uint32_t id = signal.subscribe(std::move(handler), true);
        mBusHooks.emplace(&signal, [&signal, id] { signal.unsubscribe(id); });
    }

private:
    struct Subscription {
        uint64_t mId;
        LoadedPlugin *mPlugin;
        FalconEventType mType;
        FalconEventPriority mPriority;
        bool mIgnoreCancelled;
        FalconEventHandler mHandler;
        void *mUserData;
        std::string mName;
        // cleared on unsubscribe: a dispatch already under way skips it
        bool mActive = true;
    };

    using SubscriptionList = std::vector<std::shared_ptr<Subscription>>;

    uint64_t _insertSubscription(Subscription subscription);

    // copy on write: a dispatch keeps the list it started with while handlers subscribe and unsubscribe
    void _removeSubscriptions(const std::function<bool(const Subscription &)> &matches);

    bool _loadNative(LoadedPlugin &plugin);

    // everything the plugin registered, for a disable and for a load that failed
    void _release(LoadedPlugin &plugin);

    // a load that failed after the plugin's code ran: released, and kept with its library until the manager
    // goes, since anything it left behind may still point into it
    void _retire(std::unique_ptr<LoadedPlugin> plugin);

    void _sortByDependencies();

    void _hookEventBus();

    void _updateBusHooks();

    void _unhookBusEvents();

    void _disable(LoadedPlugin &plugin);

    // one more grace wait after the scheduler gave up; false: a job is still running inside the plugin
    bool _awaitStuckJobs(LoadedPlugin &plugin);

    // keep a plugin whose teardown was abandoned with a running job alive forever
    void _detain(LoadedPlugin &plugin);

    // move plugins marked detained out of mPlugins/mRetired into the leak-on-exit store
    void _purgeDetained();

    void _closeWindows(LoadedPlugin &plugin);
    void _dispatchPluginState(FalconEventType type, LoadedPlugin &plugin);

    void _updateSubscribedTypes();

    ServerNetworkHandler &mOwner;
    PluginScheduler mScheduler;
    std::unique_ptr<PluginPermissions> mPermissions;
    PluginServices mServices;
    std::bitset<MAX_EVENT_TYPES> mSubscribedTypes;
    std::vector<std::unique_ptr<LoadedPlugin>> mPlugins;
    std::vector<std::unique_ptr<LoadedPlugin>> mRetired;
    std::unordered_map<FalconEventType, std::shared_ptr<const SubscriptionList>> mSubscriptions;
    uint64_t mNextSubscriptionId = 1;
    uint32_t mJoinHook = 0;
    uint32_t mQuitHook = 0;
    uint32_t mChatHook = 0;
    const ServerPlayer *mLeavingPlayer = nullptr;
    // each hooked signal, with what unhooks it
    std::unordered_map<const void *, std::function<void()>> mBusHooks;
};

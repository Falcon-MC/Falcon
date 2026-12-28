#pragma once

#include <falcon/falcon_api.h>

#include <cstdint>
#include <list>
#include <memory>
#include <unordered_map>

struct LoadedPlugin;
class ServerPlayer;
class VirtualContainer;

// the containers plugins keep in memory, the virtual container screens open on them; main thread only
class PluginContainers {
public:
    static PluginContainers &getInstance();

    FalconContainer *create(LoadedPlugin &plugin, uint32_t size);

    // closes its screens first; false for a container of another plugin
    bool destroy(LoadedPlugin &plugin, FalconContainer *handle);

    // null once destroyed
    std::shared_ptr<VirtualContainer> find(FalconContainer *handle) const;

    // null for a container of another plugin too
    std::shared_ptr<VirtualContainer> find(const LoadedPlugin &plugin, FalconContainer *handle) const;

    FalconContainerOpenResult open(LoadedPlugin &plugin, ServerPlayer &player, FalconContainer *handle,
                                   const char *title, FalconContainerCloseHandler onClose, void *userData);

    // whether the player's game version has the virtual container screen
    static bool supports(const ServerPlayer &player);

    // opened either way, as a virtual container or as a window; false without a screen or while it is closing
    static bool close(ServerPlayer &player, const VirtualContainer &container);

    // the close handlers run now instead of on the client's answer: the plugin is about to stop
    void closeScreens(LoadedPlugin &plugin);

    // closes its screens first
    void removePlugin(LoadedPlugin &plugin);

private:
    struct Entry {
        std::shared_ptr<VirtualContainer> mContainer;
        LoadedPlugin *mPlugin;
    };

    struct Screen {
        LoadedPlugin *mPlugin;
        ServerPlayer *mPlayer;
        FalconContainerCloseHandler mOnClose;
        void *mUserData;
    };

    // runs the handler once, whichever of the client's answer and the plugin's end comes first
    void _finish(const std::shared_ptr<Screen> &screen, FalconContainerCloseReason reason);

    static void _closeScreens(const VirtualContainer &container);

    std::unordered_map<const VirtualContainer *, Entry> mContainers;
    std::list<std::shared_ptr<Screen>> mScreens;
};

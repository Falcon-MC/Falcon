#pragma once

#include <falcon/falcon_api.h>

#include <optional>
#include <string>
#include <string_view>

struct LoadedPlugin;

class PluginServerApi {
public:
    static const FalconServerApi &get();

    struct CustomEventResult {
        std::string mData;
        bool mCancelled;
    };

    static uint64_t subscribeCustomEventText(FalconPlugin *plugin, std::string_view name, FalconEventPriority priority,
                                             int ignoreCancelled, FalconEventHandler handler, void *userData);

    static std::optional<CustomEventResult> fireCustomEventText(FalconPlugin *plugin, std::string_view name,
                                                               std::string_view data, bool cancellable);

    static void setEventDataText(FalconEvent *event, std::string_view data);

    // what the plugin made through the api and nothing else undoes: its recipes, the vanilla recipes it turned
    // off, personal sidebars and its simulated players
    static void releasePlugin(LoadedPlugin &plugin);

    static void fillCore(FalconServerApi &api);

    static void fillEvents(FalconServerApi &api);

    static void fillEntities(FalconServerApi &api);

    static void fillPlayers(FalconServerApi &api);

    static void fillWorld(FalconServerApi &api);

    static void fillItems(FalconServerApi &api);

    static void fillPermissions(FalconServerApi &api);

    static void fillPackets(FalconServerApi &api);

    static void fillContent(FalconServerApi &api);

    static void fillServices(FalconServerApi &api);

    static void fillMaps(FalconServerApi &api);

    static void fillEffects(FalconServerApi &api);

    static void fillScoreboard(FalconServerApi &api);

    static void fillContainers(FalconServerApi &api);

    static void fillData(FalconServerApi &api);

    static void fillCommands(FalconServerApi &api);

    static void fillWorldQueries(FalconServerApi &api);

    static void fillActors(FalconServerApi &api);

    static void fillAdmin(FalconServerApi &api);

    static void fillPresentation(FalconServerApi &api);

    static void fillMessages(FalconServerApi &api);

    static void fillMiddlewares(FalconServerApi &api);

    static void fillConfig(FalconServerApi &api);
};

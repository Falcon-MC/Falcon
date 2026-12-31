#pragma once

#include <falcon/falcon_api.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class PluginGeneratorSource;
struct LoadedPlugin;

// the world generators of the plugins, registered in GeneratorRegistry; main thread only
class PluginGenerators {
public:
    static PluginGenerators &getInstance();

    bool add(LoadedPlugin &plugin, const FalconGeneratorDescriptor &descriptor);

    // before the plugin's onDisable: its handlers are no longer called, and the running ones are awaited. False when
    // one did not return in time: the plugin's code must stay in memory
    bool close(LoadedPlugin &plugin);

    void removePlugin(LoadedPlugin &plugin);

private:
    std::unordered_map<const LoadedPlugin *, std::vector<std::shared_ptr<PluginGeneratorSource>>> mSources;
};

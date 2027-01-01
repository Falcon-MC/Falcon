#include <falcon/internal/InternalPlugin.hpp>

#include "Falcon/Plugin/InternalPluginBuild.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>

// the api of an internal plugin has no table: its base class, and what the loader asks the library
namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class SurfaceCommand : public Command {
    public:
        explicit SurfaceCommand(int &runs) : Command("surface", "Counts", "/surface"), mRuns(runs) {}

        bool execute(CommandOrigin &, const std::vector<std::string> &arguments) override {
            mRuns += (int) arguments.size();
            return true;
        }

    private:
        int &mRuns;
    };

    std::string gSteps;
    int gRuns = 0;
    int gHeard = 0;
    bool gEnables = true;
    bool gThrows = false;

    class SurfacePlugin : public falcon::internal::Plugin {
    public:
        void onLoad() override {
            gSteps += "load ";
            require(!registerCommand(nullptr), "no command was registered");
            require(registerCommand(std::make_shared<SurfaceCommand>(gRuns)), "the command was refused");
            require(!registerCommand(std::make_shared<SurfaceCommand>(gRuns)), "the command was registered twice");
        }

        bool onEnable() override {
            gSteps += "enable ";
            subscribe(getServer().getEventBus().before().mRainChange, [](WeatherChangeBeforeEvent &event) {
                ++gHeard;
                if (gThrows)
                    throw std::runtime_error("a listener that fails");
                event.cancel();
            });
            return gEnables;
        }

        void onDisable() override {
            gSteps += "disable ";
        }
    };
}

FALCON_INTERNAL_PLUGIN(SurfacePlugin)

namespace {
    void run() {
        ServerNetworkHandler owner("Internal plugins", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);

        const InternalPluginBuild *build = falcon_internal_plugin_build();
        const InternalPluginBuild server = FALCON_INTERNAL_BUILD;
        require(build != nullptr && std::string(build->mCommitId) == server.mCommitId
                        && std::string(build->mBuildId) == server.mBuildId
                        && std::string(build->mCompiler) == server.mCompiler && build->mGuard == server.mGuard,
                "the library says it was built for another server");

        auto &plugins = const_cast<std::vector<std::unique_ptr<LoadedPlugin>> &>(owner.getPluginManager().getPlugins());
        LoadedPlugin &loaded = *plugins.emplace_back(std::make_unique<LoadedPlugin>());
        loaded.mDescription.mName = "Surface";
        loaded.mDescription.mRuntime = "internal";
        loaded.mDataFolder = (ServerPaths::getRoot() / "data").string();
        require(falcon_internal_plugin_entry(owner, loaded, &loaded.mCallbacks) == 1, "the plugin was not made");
        auto &plugin = *static_cast<SurfacePlugin *>(loaded.mInstance.get());
        require(&plugin.getServer() == &owner && &plugin.getLoadedPlugin() == &loaded && plugin.getName() == "Surface"
                        && plugin.getDataFolder() == loaded.mDataFolder,
                "what the plugin knows of itself");

        const auto rains = [&] {
            level.setRainingState(false);
            owner.setRaining(owner.getWorlds().getDefault(), true);
            return level.isRaining();
        };
        const FalconPluginCallbacks &callbacks = loaded.mCallbacks;
        callbacks.onLoad(callbacks.userData);
        require(loaded.mCommands == std::vector<std::string>{"surface"}, "the command does not belong to the plugin");
        ServerCommandOrigin console(&owner);
        require(owner.getCommands().dispatch(console, "surface one two") && gRuns == 2, "the command does not run");

        require(rains() && gHeard == 0, "a listener before the plugin is enabled");
        require(callbacks.onEnable(callbacks.userData) == 1 && !rains() && gHeard == 1, "the listener does not work");
        gThrows = true;
        require(rains() && gHeard == 2, "an exception of a listener got out");
        gThrows = false;
        plugin.unsubscribeAll();
        require(rains() && gHeard == 2, "a listener stayed");

        gEnables = false;
        require(callbacks.onEnable(callbacks.userData) == 0 && rains() && gHeard == 2,
                "the listener of a plugin that did not start");
        gEnables = true;
        require(callbacks.onEnable(callbacks.userData) == 1 && !rains(), "the plugin did not start again");
        callbacks.onDisable(callbacks.userData);
        require(rains() && gHeard == 3, "the listener of a disabled plugin");
        require(gSteps == "load enable enable enable disable ", "the steps: " + gSteps);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto root = std::filesystem::temp_directory_path()
                      / ("falcon-internal-plugin-"
                         + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    ServerPaths::setRoot(root);
    int result = 0;
    try {
        run();
        std::cout << "internal plugin tests passed" << std::endl;
    } catch (const std::exception &error) {
        std::clog << "FAILED: " << error.what() << std::endl;
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    return result;
}

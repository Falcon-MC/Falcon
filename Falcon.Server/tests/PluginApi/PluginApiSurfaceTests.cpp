#include "PluginApiTestSupport.h"

#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace {
    using namespace PluginApiTests;

    struct Area {
        const char *mName;
        std::vector<Case> (*mCases)();
    };

    const Area AREAS[] = {
            {"entities", &entityCases},
            {"players", &playerCases},
            {"presentation", &presentationCases},
            {"items", &itemCases},
            {"world", &worldCases},
            {"content", &contentCases},
            {"server", &serverCases},
            {"bad-arguments", &badArgumentCases},
            {"player-events", &playerEventCases},
            {"login-events", &loginEventCases},
            {"entity-events", &entityEventCases},
            {"block-events", &blockEventCases},
            {"inventory-events", &inventoryEventCases},
            {"wasm", &wasmCases},
            {"server-events", &serverEventCases},
    };

    // only what cannot run without a real client or an outside service; keep it short
    const std::vector<PluginApiCoverage::Exception> EXCEPTIONS = {};

    // with a name, only the areas and cases that hold it, and no coverage
    int run(const std::filesystem::path &directory, const char *only) {
        int failures = 0;
        int count = 0;
        for (const Area &area: AREAS) {
            for (const Case &entry: area.mCases()) {
                const std::string name = std::string(area.mName) + "/" + entry.mName;
                if (only != nullptr && name.find(only) == std::string::npos)
                    continue;
                ++count;
                // nothing one server saved is there for the next
                const std::filesystem::path root = directory / std::to_string(count);
                std::filesystem::create_directories(root);
                ServerPaths::setRoot(root);
                try {
                    Server server;
                    entry.mRun(server);
                } catch (const std::exception &error) {
                    std::clog << "FAILED " << name << ": " << error.what() << '\n';
                    ++failures;
                }
            }
        }
        std::cout << count << " plugin api cases, " << failures << " failed\n";
        if (only == nullptr)
            failures += PluginApiCoverage::report(FALCON_PLUGIN_API_HEADERS, EXCEPTIONS);
        return failures == 0 ? 0 : 1;
    }
}

// every function and every event of the plugin api, through the C++ wrapper: what it does on the server, then whether
// the header holds something no case reached
int main(int argc, char **argv) {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-plugin-api-surface-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    EntityDefinitions::initialize();
    const int result = run(directory, argc > 1 ? argv[1] : nullptr);
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

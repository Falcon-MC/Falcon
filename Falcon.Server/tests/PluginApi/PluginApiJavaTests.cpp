#include "PluginApiTestSupport.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/ServerActor.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

// the same functions through the Java plugin of tests/PluginApi/java, on the same counting table
namespace {
    using namespace PluginApiTests;

    const char *const PLUGIN = "SurfaceJava";
    const char *const SERVICE = "surface:java";

    // the one the Java plugin answers through: a problem is what it found wrong
    void ask(Server &server, const std::string &request) {
        const auto answer = server.plugin().services().call(SERVICE, request);
        require(answer.has_value(), "the Java plugin does not answer");
        require(answer->empty(), request + ": " + *answer);
    }

    void start(Server &server) {
        PluginManager &plugins = server.mOwner.getPluginManager();
        plugins.loadAll(FALCON_TEST_JAVA_PLUGINS);
        plugins.enableAll();
        require(server.plugin().services().has(SERVICE), "the Java plugin did not start");
    }

    // the functions Java calls through the server's own stand-ins: they attach the thread they come back on
    void workers(Server &server) {
        ask(server, "workers");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        for (bool done = false; !done;) {
            server.mOwner.getPluginManager().tick();
            done = server.plugin().services().call(SERVICE, "workers-done") == "";
            require(done || std::chrono::steady_clock::now() < deadline, "the job did not finish");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ask(server, "table " + std::to_string(reinterpret_cast<uintptr_t>(&PluginApiCoverage::table())));
    }

    void callbacks(Server &server) {
        ask(server, "callbacks");
        for (int tick = 0; tick < 3; ++tick)
            server.mOwner.getPluginManager().tick();
        ask(server, "ticked");
    }

    void content(Server &server) {
        ask(server, "content");
        server.hold("surfacejava:wand");
        ServerTickProbe::useItem(server.mOwner, server.mPlayer);
        server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
        server.player().inventory().clear();
        server.setBlock(Vector3i(4, 100, 2), "surfacejava:lamp");
        server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
        BlockActionHandler::breakBlock(server.mOwner, server.mPlayer, Vector3i(4, 100, 2));
        const falcon::Entity ghost = server.spawn("surfacejava:ghost", {4.5, 100, 2.5});
        static_cast<ServerActor &>(Server::actorOf(ghost)).tick(server.mOwner);
        server.clickEntity(server.mPlayer, ghost, false);
        ask(server, "content-used");
    }

    void middlewares(Server &server) {
        ask(server, "middlewares");
        Watch<falcon::PlayerChatEvent> said;
        TextPacket line;
        line.mType = TextPacket::Type::Chat;
        line.mSourceName = "Tester";
        line.mMessage = "hello";
        server.receive(server.mPlayer, line);
        said.expect(0, "the held line");
        ask(server, "release");
        server.flush();
        server.tick();
        said.expect(1, "the released line");
        ask(server, "middlewares");
        server.receive(server.mPlayer, line);
        ask(server, "refuse");
        server.flush();
        server.tick();
        require(!falcon::Server::findPlayer("Tester") || server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()),
                "the player was not disconnected");
    }

    // the events of other plugins, and one a plugin made up
    void otherPlugins(Server &server) {
        ask(server, "listen");
        require(server.plugin().services().fire("surface:news", "fresh", true).data == "fresh", "the news changed");
        PluginManager &manager = server.mOwner.getPluginManager();
        auto &loaded = const_cast<std::vector<std::unique_ptr<LoadedPlugin>> &>(manager.getPlugins());
        loaded.push_back(std::make_unique<LoadedPlugin>());
        loaded.back()->mDescription.mName = "Other";
        loaded.back()->mDescription.mVersion = "0.1.0";
        loaded.back()->mDescription.mRuntime = "native";
        manager.enableAll();
        ask(server, "heard");
        // the last one goes first: Java hears it
        manager.disableAll();
    }

    void shutdown(Server &server) {
        ask(server, "shutdown");
        require(ServerTickProbe::isStopping(server.mOwner), "the server does not stop");
    }

    std::vector<Case> cases() {
        std::vector<Case> all = {{"workers", &workers}};
        for (const char *name: {"server", "players", "inventory", "screens", "entities", "levels", "worlds", "items",
                                "scoreboard", "messages", "maps"})
            all.push_back({name, [name](Server &server) { ask(server, name); }});
        all.push_back({"callbacks", &callbacks});
        all.push_back({"content", &content});
        all.push_back({"middlewares", &middlewares});
        all.push_back({"other-plugins", &otherPlugins});
        all.push_back({"shutdown", &shutdown});

        const std::pair<const char *, std::vector<Case>> areas[] = {
                {"player-events", playerEventCases()},       {"login-events", loginEventCases()},
                {"entity-events", entityEventCases()},       {"block-events", blockEventCases()},
                {"inventory-events", inventoryEventCases()}, {"content", contentCases()},
                {"server-events", serverEventCases()}};
        for (const auto &[area, entries]: areas) {
            for (const Case &entry: entries) {
                // of the content, those with events of their own; "plugins" stops the Java plugin too
                if ((std::string(area) == "content" && entry.mName != "packs" && entry.mName != "generators")
                    || entry.mName == "plugins")
                    continue;
                all.push_back({std::string(area) + "-" + entry.mName, [entry](Server &server) {
                                   ask(server, "listen");
                                   if (entry.mName == "packs")
                                       ask(server, "offer");
                                   if (entry.mName == "left-behind")
                                       ask(server, "leave");
                                   entry.mRun(server);
                                   // a case may have stopped every plugin
                                   if (server.plugin().services().has(SERVICE))
                                       ask(server, "heard");
                               }});
            }
        }
        return all;
    }
}

int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : nullptr;
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-plugin-api-java-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    EntityDefinitions::initialize();
    PluginApiCoverage::countOnly(PLUGIN);
    int failures = 0;
    int count = 0;
    for (const Case &entry: cases()) {
        // the first case gives Java the counting table
        if (only != nullptr && count != 0 && entry.mName.find(only) == std::string::npos)
            continue;
        const auto root = directory / std::to_string(++count);
        std::filesystem::create_directories(root);
        ServerPaths::setRoot(root);
        try {
            Server server;
            start(server);
            entry.mRun(server);
        } catch (const std::exception &error) {
            std::clog << "FAILED java/" << entry.mName << ": " << error.what() << '\n';
            ++failures;
        }
    }
    std::cout << count << " plugin api cases in Java, " << failures << " failed\n";
    if (only == nullptr)
        failures += PluginApiCoverage::report(
                FALCON_PLUGIN_API_HEADERS,
                {{"runAsync", "called through the stand-in of the Java host, in workers()"},
                 {"registerGenerator", "called through the stand-in of the Java host, in workers()"}});
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return failures == 0 ? 0 : 1;
}

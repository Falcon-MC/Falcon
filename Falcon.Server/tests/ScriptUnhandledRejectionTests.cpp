#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ILogEndPoint.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Binding/ScriptApi.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writeFile(const std::filesystem::path &path, const std::string &contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    }

    // one rejection nobody handles, one handled at once, one handled a microtask later and one handled after a
    // synchronous event dispatch (addEffect pumps jobs while this code is still running): only the first is logged.
    // A Symbol and an error whose stack getter throws cannot be formatted plainly and are logged with a fallback.
    const char *const REJECTIONS = R"JS(
import { system, world } from "@minecraft/server";

Promise.reject(new Error("lost-rejection"));
Promise.reject(new Error("caught-rejection")).catch(() => {});
const late = Promise.reject(new Error("late-rejection"));
Promise.resolve().then(() => late.catch(() => {}));
Promise.reject(Symbol("symbol-rejection"));
const getter = new Error("getter-rejection");
Object.defineProperty(getter, "stack", { get() { throw new Error("stack-getter-threw"); } });
Promise.reject(getter);

world.afterEvents.effectAdd.subscribe(() => console.warn("rejections:dispatched"));
system.run(() => {
    const cow = world.getDimension("overworld").getEntities({ type: "minecraft:cow" })[0];
    const dispatched = Promise.reject(new Error("dispatch-rejection"));
    cow.addEffect("speed", 100);
    dispatched.catch(() => {});
    system.run(() => console.warn("rejections:done"));
});
)JS";

    class CollectEndPoint final : public ILogEndPoint {
    public:
        void log(const LogDetails &details) override {
            std::lock_guard<std::mutex> lock(mMutex);
            mMessages.push_back(details.mMessage);
        }

        std::vector<std::string> messages() {
            std::lock_guard<std::mutex> lock(mMutex);
            return mMessages;
        }

    private:
        std::mutex mMutex;
        std::vector<std::string> mMessages;
    };

    size_t countContaining(const std::vector<std::string> &messages, const std::string &needle) {
        size_t count = 0;
        for (const std::string &message: messages) {
            if (message.find(needle) != std::string::npos)
                ++count;
        }
        return count;
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path pack = directory / "packs" / "rejections";
        writeFile(pack / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"rejections\", \"uuid\": "
                  "\"00000000-0000-4000-8000-700000000001\", \"version\": [1, 0, 0], \"min_engine_version\": [1, 21, "
                  "0]}, \"modules\": [{\"type\": \"script\", \"language\": \"javascript\", \"uuid\": "
                  "\"00000000-0000-4000-9000-700000000001\", \"entry\": \"scripts/main.js\", \"version\": [1, 0, 0]}], "
                  "\"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"2.0.0\"}]}\n");
        writeFile(pack / "scripts" / "main.js", REJECTIONS);

        auto collect = std::make_shared<CollectEndPoint>();
        BedrockLog::addEndPoint(collect);
        {
            ServerNetworkHandler owner("Script unhandled rejections", "", 1);
            ScriptEngine &engine = owner.getScriptEngine();
            engine.bindHost(owner);
            BehaviorPackManager manager;
            manager.discover((directory / "packs").string());
            require(engine.loadPacks(manager.getPacks()) == 1, "the rejections pack did not start");
            World &world = owner.getWorlds().getDefault();
            world.getOverworld().insertChunk(LevelChunk(0, 0));
            require(owner.spawnActor(world.getOverworld(), "minecraft:cow", Vector3f(0.5f, 100.0f, 0.5f)) != nullptr,
                    "no fixture cow");
            engine.startup();
            for (int64_t tick = 0; tick < 5; ++tick)
                engine.tick(tick);
            for (const std::unique_ptr<ScriptApi> &api: engine.getApis())
                require(!JS_HasException(api->context()), "logging a rejection left an exception pending");

            std::vector<std::string> messages;
            for (int attempt = 0; attempt < 200; ++attempt) {
                BedrockLog::flush();
                messages = collect->messages();
                if (countContaining(messages, "rejections:done") > 0)
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            require(countContaining(messages, "rejections:done") > 0, "the rejections pack never finished");
            const size_t lost = countContaining(messages, "lost-rejection");
            require(lost == 1, "the unhandled rejection was logged " + std::to_string(lost) + " times, expected 1");
            require(countContaining(messages, "rejections:dispatched") == 1, "addEffect did not dispatch its event");
            require(countContaining(messages, "Unhandled promise rejection") == 3,
                    "expected 3 unhandled rejections, got "
                            + std::to_string(countContaining(messages, "Unhandled promise rejection")));
            require(countContaining(messages, "caught-rejection") == 0, "a caught rejection was logged");
            require(countContaining(messages, "late-rejection") == 0, "a rejection handled a microtask later was logged");
            require(countContaining(messages, "dispatch-rejection") == 0,
                    "a rejection handled after a synchronous event dispatch was logged");
            require(countContaining(messages, "Unhandled promise rejection: (reason cannot be shown)") == 1,
                    "the Symbol rejection was not logged with the fallback reason");
            require(countContaining(messages, "Unhandled promise rejection: Error: getter-rejection") == 1,
                    "the rejection with a throwing stack getter was not logged");
            require(countContaining(messages, "stack-getter-threw") == 0, "the throwing stack getter leaked its error");
            engine.shutdown();
        }
        BedrockLog::removeEndPoint(collect);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-rejections-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        writeFile(directory / "config" / "default" / "permissions.json", R"({"allowed_modules": ["*"]})");
        run(directory);
        std::cout << "unhandled rejection checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << "Script unhandled rejection regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

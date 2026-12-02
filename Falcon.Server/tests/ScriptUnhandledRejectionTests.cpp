#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ILogEndPoint.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"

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

    // one rejection nobody handles, one handled at once and one handled a microtask later: only the first is logged
    const char *const REJECTIONS = R"JS(
import { system } from "@minecraft/server";

Promise.reject(new Error("lost-rejection"));
Promise.reject(new Error("caught-rejection")).catch(() => {});
const late = Promise.reject(new Error("late-rejection"));
Promise.resolve().then(() => late.catch(() => {}));
system.run(() => console.warn("rejections:done"));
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
            engine.startup();
            for (int64_t tick = 0; tick < 3; ++tick)
                engine.tick(tick);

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
            require(countContaining(messages, "Unhandled promise rejection") == 1,
                    "a rejection that was handled was logged as unhandled");
            require(countContaining(messages, "caught-rejection") == 0, "a caught rejection was logged");
            require(countContaining(messages, "late-rejection") == 0, "a rejection handled a microtask later was logged");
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

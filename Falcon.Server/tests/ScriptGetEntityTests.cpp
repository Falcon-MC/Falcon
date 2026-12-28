#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ILogEndPoint.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/GameRules.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// tick() returns at once while the server does not listen: the main thread task step of a tick, where a removed
// entity leaves the world
class ServerTickProbe {
public:
    static void runMainThreadTasks(ServerNetworkHandler &owner) {
        std::vector<std::function<void()>> tasks;
        tasks.swap(owner.mMainThreadTasks);
        for (const std::function<void()> &task: tasks)
            task();
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writeFile(const std::filesystem::path &path, const std::string &contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    }

    // world.getEntity finds a dropped item and a mob that was just killed but is still loaded, as BDS does
    const char *const GET_ENTITY = R"JS(
import { ItemStack, system, world } from "@minecraft/server";

system.run(() => {
    const dimension = world.getDimension("overworld");
    const item = dimension.spawnItem(new ItemStack("minecraft:stick", 1), { x: 0.5, y: 100, z: 0.5 });
    const pig = dimension.spawnEntity("minecraft:pig", { x: 2.5, y: 100, z: 0.5 });
    pig.kill();
    const foundItem = world.getEntity(item.id);
    const foundPig = world.getEntity(pig.id);
    console.warn("getEntity:item=" + (foundItem ? foundItem.typeId : "undefined")
        + ";dyingPig=" + (foundPig ? foundPig.typeId : "undefined")
        + ";missing=" + world.getEntity("-123456789"));
});

world.beforeEvents.entityRemove.subscribe((event) => {
    console.warn("beforeRemove:" + event.removedEntity.typeId + ":" + event.removedEntity.isValid);
});
world.afterEvents.entityRemove.subscribe((event) => {
    console.warn("afterRemove:" + event.typeId + ":" + (world.getEntity(event.removedEntityId) === undefined));
});
world.afterEvents.entitySpawn.subscribe((event) => {
    console.warn("entitySpawn:" + event.entity.typeId + ":" + event.cause + ":" + event.entity.isValid);
});
world.afterEvents.entityLoad.subscribe((event) => {
    console.warn("entityLoad:" + event.entity.typeId + ":" + event.entity.isValid);
});

// a dropped item is an entity like another, and a removed entity is gone within the same callback
system.run(() => {
    const dimension = world.getDimension("overworld");
    const at = { x: 8.5, y: 100, z: 8.5 };
    dimension.spawnItem(new ItemStack("minecraft:dirt", 1), at);
    dimension.spawnEntity("minecraft:cow", at);
    const near = (options) => dimension.getEntities({ location: at, maxDistance: 1, ...options });
    const types = (options) => near(options).map((entity) => entity.typeId).sort().join(",");
    const inBlock = () => dimension.getEntitiesAtBlockLocation({ x: 8, y: 100, z: 8 }).length;
    const inRay = () => dimension.getEntitiesFromRay({ x: 8.5, y: 100.1, z: 6.5 }, { x: 0, y: 0, z: 1 },
                                                     { maxDistance: 4, ignoreBlockCollision: true }).length;
    const report = [types(), types({ type: "minecraft:item" }), types({ type: "item" }),
                    types({ excludeTypes: ["item"] }), inBlock(), inRay()];
    const found = near();
    for (const entity of found)
        entity.remove();
    report.push(found.map((entity) => entity.isValid).join(","), types(), inBlock(), inRay());
    for (const entity of found) {
        try {
            entity.remove();
            report.push("removed twice");
        } catch (error) {
            report.push(error.name);
        }
    }
    console.warn("removeEntity:" + report.join("|") + ";");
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

    std::string findLine(const std::vector<std::string> &messages, const std::string &needle) {
        for (const std::string &message: messages) {
            const size_t at = message.find(needle);
            if (at != std::string::npos)
                return message.substr(at);
        }
        return {};
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path pack = directory / "packs" / "getentity";
        writeFile(pack / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"getentity\", \"uuid\": "
                  "\"00000000-0000-4000-8000-710000000001\", \"version\": [1, 0, 0], \"min_engine_version\": [1, 21, "
                  "0]}, \"modules\": [{\"type\": \"script\", \"language\": \"javascript\", \"uuid\": "
                  "\"00000000-0000-4000-9000-710000000001\", \"entry\": \"scripts/main.js\", \"version\": [1, 0, 0]}], "
                  "\"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"2.0.0\"}]}\n");
        writeFile(pack / "scripts" / "main.js", GET_ENTITY);

        auto collect = std::make_shared<CollectEndPoint>();
        BedrockLog::addEndPoint(collect);
        {
            ServerNetworkHandler owner("Script getEntity", "", 1);
            ScriptEngine &engine = owner.getScriptEngine();
            engine.bindHost(owner);
            BehaviorPackManager manager;
            manager.discover((directory / "packs").string());
            require(engine.loadPacks(manager.getPacks()) == 1, "the getEntity pack did not start");
            engine.startup();
            EntityDefinitions::initialize();
            Level &level = owner.getWorlds().getDefault().getOverworld();
            // Only the stick should survive the test. The dying pig would also drop random loot.
            level.getGameRules().setFromString("domobloot", "false");
            level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
            for (int64_t tick = 0; tick < 3; ++tick)
                engine.tick(tick);

            const auto waitFor = [&collect](const std::string &needle) {
                std::string line;
                for (int attempt = 0; attempt < 200 && line.empty(); ++attempt) {
                    BedrockLog::flush();
                    line = findLine(collect->messages(), needle);
                    if (line.empty())
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                return line;
            };
            const std::string line = waitFor("getEntity:");
            require(!line.empty(), "the getEntity pack never reported");
            require(line.find("item=minecraft:item") != std::string::npos, "a dropped item was not found: " + line);
            require(line.find("dyingPig=minecraft:pig") != std::string::npos, "a dying pig was not found: " + line);
            require(line.find("missing=undefined") != std::string::npos, "an unknown id was found: " + line);

            const std::string removal = waitFor("removeEntity:");
            require(removal.find("removeEntity:minecraft:cow,minecraft:item|minecraft:item|minecraft:item|minecraft:cow"
                                 "|2|2|false,false||0|0|InvalidEntityError|InvalidEntityError;") == 0,
                    "the queries or the removal differ: " + removal);
            ServerTickProbe::runMainThreadTasks(owner);
            ItemActorHandler::tickItemActors(owner);
            require(!waitFor("beforeRemove:minecraft:cow:true").empty(), "the cow was missing before removal");
            require(!waitFor("afterRemove:minecraft:cow:true").empty(), "the cow was still loaded after removal");
            require(!waitFor("beforeRemove:minecraft:item:true").empty(), "the item was missing before removal");
            require(!waitFor("afterRemove:minecraft:item:true").empty(), "the item was still loaded after removal");
            require(!waitFor("entitySpawn:minecraft:item:Spawned:true").empty(), "the fresh item did not report its spawn");

            std::vector<Tag> savedItems;
            for (const std::unique_ptr<ItemActor> &item: owner.getItemEntities())
                savedItems.push_back(item->saveNbt());
            require(savedItems.size() == 1, "expected the surviving stick to be saved");
            ItemActorHandler::unloadItemsInChunk(owner, level, 0, 0);
            owner.spawnStoredActors(level, savedItems);
            require(!waitFor("entitySpawn:minecraft:item:Loaded:true").empty(), "the restored item did not report its spawn");
            require(!waitFor("entityLoad:minecraft:item:true").empty(), "the restored item did not report its load");
            engine.shutdown();
        }
        BedrockLog::removeEndPoint(collect);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-getentity-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        writeFile(directory / "config" / "default" / "permissions.json", R"({"allowed_modules": ["*"]})");
        run(directory);
        std::cout << "getEntity checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << "Script getEntity regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginGenerators.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerHost.h"
#include "Server/ServerPaths.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <wasmtime.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    enum class Behaviour { Terrain, GiveUp, Throw, UnknownBlock, UnknownBiome, CallServer, Slow };

    struct Terrain {
        std::atomic<Behaviour> mBehaviour{Behaviour::Terrain};
        std::atomic<int> mCalls{0};
        std::atomic<int> mRunning{0};
        std::atomic<bool> mServerAnswered{false};
        std::mutex mMutex;
        std::set<std::thread::id> mThreads;
    };

    size_t position(int32_t x, int32_t y, int32_t z, uint32_t height) {
        return (size_t) (x * 16 + z) * height + (size_t) y;
    }

    // a stone floor, dirt marking the chunk, water on the eastern half's biome
    int generate(const FalconChunkRequest *request, uint16_t *blocks, uint8_t *biomes, void *userData) {
        auto &terrain = *static_cast<Terrain *>(userData);
        terrain.mCalls++;
        {
            std::lock_guard<std::mutex> lock(terrain.mMutex);
            terrain.mThreads.insert(std::this_thread::get_id());
        }
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                blocks[position(x, 0, z, request->height)] = 1;
        }
        blocks[position(3, 100, 5, request->height)] = (uint16_t) (2 + (request->chunkX & 1));
        for (int32_t column = 128; column < 256; ++column)
            biomes[column] = 1;

        switch (terrain.mBehaviour.load()) {
            case Behaviour::GiveUp:
                return 0;
            case Behaviour::Throw:
                throw std::runtime_error("broken generator");
            case Behaviour::UnknownBlock:
                blocks[7] = 4;
                return 1;
            case Behaviour::UnknownBiome:
                biomes[7] = 2;
                return 1;
            case Behaviour::CallServer:
                terrain.mServerAnswered = PluginServerApi::get().serverWorldCount() != 0;
                return 1;
            case Behaviour::Slow:
                terrain.mRunning++;
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                terrain.mRunning--;
                return 1;
            default:
                return 1;
        }
    }

    const FalconGeneratorBlock BLOCKS[] = {
            {"minecraft:stone", nullptr}, {"dirt", nullptr}, {"minecraft:oak_log", R"({"pillar_axis":"x"})"}};
    const char *const BIOMES[] = {"minecraft:desert", "minecraft:ocean"};

    FalconGeneratorDescriptor descriptorOf(const char *name, Terrain &terrain) {
        return FalconGeneratorDescriptor{name, BLOCKS, 3, BIOMES, 2, &generate, &terrain};
    }

    class Host {
    public:
        Host(const std::string &levelName, const std::string &autoload, bool plugins) {
            require(mHost.acquire(), "could not acquire the host");
            ServerHostOptions options;
            options.bindAddress = "127.0.0.1";
            options.portOverride = 0;
            options.plugins = plugins;
            options.properties = {{"level-name", levelName},       {"worlds-autoload", autoload},
                                  {"level-seed", "1"},             {"max-threads", "4"},
                                  {"online-mode", "false"},        {"network-encryption", "false"},
                                  {"view-distance", "4"},          {"tick-distance", "4"},
                                  {"check-version-updates", "false"}, {"auto-compaction-interval", "0"}};
            mStarted = mHost.start(options);
        }

        ~Host() {
            mHost.stop();
            mHost.release();
        }

        ServerNetworkHandler &handler() {
            return mHost.getHandler();
        }

        ServerHost mHost;
        bool mStarted = false;
    };

    std::string blockAt(Level &level, int32_t x, int32_t y, int32_t z) {
        return level.getBlockState(x, y, z).mName;
    }

    void requireTerrain(Level &level, int32_t chunkX, int32_t chunkZ, const std::string &how) {
        const int32_t x = chunkX * 16;
        const int32_t z = chunkZ * 16;
        require(level.isChunkPopulated(chunkX, chunkZ), how + ": the chunk is not finished");
        require(blockAt(level, x + 15, LevelChunk::MIN_Y, z + 15) == "minecraft:stone", how + ": no floor");
        require(blockAt(level, x + 3, LevelChunk::MIN_Y + 100, z + 5)
                        == ((chunkX & 1) == 0 ? "minecraft:dirt" : "minecraft:oak_log"),
                how + ": the mark is missing");
        require(blockAt(level, x + 5, LevelChunk::MIN_Y + 100, z + 3) == "minecraft:air",
                how + ": x and z are mixed up");
        const LevelChunk &chunk = level.getChunk(chunkX, chunkZ);
        require(chunk.getBiomeAt(0, 0, 0) != chunk.getBiomeAt(15, 0, 0)
                        && chunk.getBiomeAt(0, 0, 15) == chunk.getBiomeAt(0, 100, 0),
                how + ": the biomes are wrong");
    }

    void buildOn(Level &level, int32_t chunkX, int32_t chunkZ) {
        level.setBlockState(chunkX * 16 + 8, 64, chunkZ * 16 + 8, BlockState("minecraft:gold_block"));
        level.setBlockState(chunkX * 16 + 8, LevelChunk::MIN_Y, chunkZ * 16 + 8, BlockState("minecraft:gold_block"));
        level.getChunk(chunkX, chunkZ).setBlock(8, 64, 8, 1, BlockState("minecraft:water"));
    }

    void requireBuilding(Level &level, int32_t chunkX, int32_t chunkZ, const std::string &how) {
        require(blockAt(level, chunkX * 16 + 8, 64, chunkZ * 16 + 8) == "minecraft:gold_block"
                        && blockAt(level, chunkX * 16 + 8, LevelChunk::MIN_Y, chunkZ * 16 + 8)
                                   == "minecraft:gold_block",
                how + ": the blocks placed before its terrain are gone");
        require(level.getChunk(chunkX, chunkZ).getBlock(8, 64, 8, 1).mName == "minecraft:water",
                how + ": the second layer placed before its terrain is gone");
    }

    // through the workers, as a player's view does
    void stream(Level &level, const std::vector<std::pair<int32_t, int32_t>> &chunks, std::chrono::milliseconds limit) {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        for (bool done = false; !done && std::chrono::steady_clock::now() < deadline;) {
            done = true;
            for (const auto &[x, z]: chunks) {
                if (level.isChunkPopulated(x, z))
                    continue;
                done = false;
                level.requestChunkAsync(x, z);
            }
            level.drainCompletedChunks();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void unload(ServerHost &host, const std::string &name) {
        std::string error;
        require(host.getHandler().unloadWorld(name, error), "could not unload " + name + ": " + error);
        for (int tick = 0; tick < 100 && host.getHandler().getWorlds().find(name) != nullptr; ++tick)
            host.tick();
        require(host.getHandler().getWorlds().find(name) == nullptr, name + " stayed loaded");
    }

    void refusedDescriptors(FalconPlugin *handle, Terrain &terrain) {
        const FalconServerApi &api = PluginServerApi::get();
        const auto refused = [&](const FalconGeneratorDescriptor &descriptor, const std::string &what) {
            require(api.registerGenerator(handle, &descriptor) == 0, what + " was accepted");
        };
        for (const char *name: {"", "With Space", "UPPER", "flat", "overworld", "nether"})
            refused(descriptorOf(name, terrain), std::string("the name '") + name + "'");
        refused(descriptorOf(std::string(65, 'a').c_str(), terrain), "a long name");

        FalconGeneratorDescriptor descriptor = descriptorOf("test:bad", terrain);
        const FalconGeneratorBlock unknown[] = {{"minecraft:no_such_block", nullptr}};
        descriptor.blocks = unknown;
        descriptor.blockCount = 1;
        refused(descriptor, "an unknown block");
        const FalconGeneratorBlock wrongState[] = {{"minecraft:oak_log", R"({"pillar_axis":"w"})"}};
        descriptor.blocks = wrongState;
        refused(descriptor, "an unknown state");
        descriptor = descriptorOf("test:bad", terrain);
        const char *const biome[] = {"minecraft:no_such_biome"};
        descriptor.biomes = biome;
        descriptor.biomeCount = 1;
        refused(descriptor, "an unknown biome");
        descriptor = descriptorOf("test:bad", terrain);
        descriptor.handler = nullptr;
        refused(descriptor, "a generator without a handler");
        require(!GeneratorRegistry::contains("test:bad"), "a refused generator is registered");
    }

    void nativeGenerators() {
        const FalconServerApi &api = PluginServerApi::get();
        Terrain terrain;
        {
            Host host("World", "", false);
            require(host.mStarted, "the server did not start");
            LoadedPlugin plugin;
            plugin.mDescription.mName = "Terrain";
            plugin.mEnabled = true;
            FalconPlugin *handle = PluginManager::toHandle(plugin);
            refusedDescriptors(handle, terrain);

            const FalconGeneratorDescriptor descriptor = descriptorOf("test:floor", terrain);
            require(api.registerGenerator(handle, &descriptor) == 1, "the generator was refused");
            require(api.registerGenerator(handle, &descriptor) == 0, "a taken name was accepted");

            require(api.serverCreateWorld("Sky", "7", "test:missing") == 0, "an unknown generator made a world");
            require(api.serverCreateWorld("Sky", "7", "nether") == 0, "the nether's generator made an overworld");
            for (const Behaviour broken: {Behaviour::GiveUp, Behaviour::Throw, Behaviour::UnknownBlock,
                                          Behaviour::UnknownBiome}) {
                terrain.mBehaviour = broken;
                require(api.serverCreateWorld("Sky", "7", "test:floor") == 0, "a broken generator made a world");
                std::this_thread::sleep_for(std::chrono::milliseconds(1100));
            }
            require(!fs::exists(fs::path(WorldManager::getWorldsDirectory()) / "Sky"),
                    "a world that could not be made left files");

            // reading a level from the handler would ask for the chunk being made
            terrain.mBehaviour = Behaviour::CallServer;
            require(api.serverCreateWorld("Sky", "7", "test:floor") == 1, "the world was not made");
            require(!terrain.mServerAnswered, "a generator could call the server");
            terrain.mBehaviour = Behaviour::Terrain;
            require(api.serverCreateWorld("Sky", "7", "test:floor") == 0, "a world was made twice");
            require(WorldManager::getStoredGenerator("Sky") == "test:floor", "level.dat has no generator");
            require(WorldManager::getStoredGenerator("World").empty(), "a vanilla world got a generator");

            Level &level = host.handler().getWorlds().find("Sky")->getOverworld();
            require(level.getSeed() == 7, "the seed was lost");
            level.getChunk(40, 40);
            requireTerrain(level, 40, 40, "a chunk read at once");

            std::vector<std::pair<int32_t, int32_t>> view;
            for (int32_t x = -36; x < -20; ++x) {
                for (int32_t z = 20; z < 28; ++z)
                    view.emplace_back(x, z);
            }
            {
                std::lock_guard<std::mutex> lock(terrain.mMutex);
                terrain.mThreads.clear();
            }
            const auto start = std::chrono::steady_clock::now();
            stream(level, view, std::chrono::seconds(20));
            const double elapsed =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            for (const auto &[x, z]: view)
                requireTerrain(level, x, z, "a streamed chunk");
            require(terrain.mThreads.count(std::this_thread::get_id()) == 0, "a streamed chunk was made in the tick");
            std::cout << view.size() << " native chunks in " << elapsed << " ms on " << terrain.mThreads.size()
                      << " threads\n";

            // a failure leaves the chunk out, whichever way it was asked for, and it is made once the plugin works
            terrain.mBehaviour = Behaviour::GiveUp;
            stream(level, {{60, 60}}, std::chrono::milliseconds(200));
            require(!level.isChunkResident(60, 60), "a failed chunk was installed");
            level.getChunk(61, 60);
            require(!level.isChunkPopulated(61, 60) && !level.getChunk(61, 60).isDirty(),
                    "a failed chunk would be saved");
            buildOn(level, 61, 60);
            level.getChunk(62, 60);
            buildOn(level, 62, 60);
            terrain.mBehaviour = Behaviour::Terrain;
            stream(level, {{60, 60}, {61, 60}}, std::chrono::seconds(5));
            requireTerrain(level, 60, 60, "a chunk that failed once");
            requireTerrain(level, 61, 60, "a chunk read at once that failed");
            requireBuilding(level, 61, 60, "a chunk that failed once");

            // built over, saved, and not made again
            level.setBlockState(-36 * 16, 10, 20 * 16, BlockState("minecraft:gold_block"));
            unload(host.mHost, "Sky");
            require(api.serverLoadWorld("Sky", 0, nullptr) == 1, "the world did not load again");
            Level &again = host.handler().getWorlds().find("Sky")->getOverworld();
            require(again.getSeed() == 7 && again.getGeneratorName() == "test:floor",
                    "the world changed when reloaded");
            again.getChunk(-36, 20);
            requireTerrain(again, -36, 20, "a saved chunk");
            require(blockAt(again, -36 * 16, 10, 20 * 16) == "minecraft:gold_block", "a change was lost");
            stream(again, {{62, 60}}, std::chrono::seconds(5));
            requireTerrain(again, 62, 60, "a failed chunk saved with blocks");
            requireBuilding(again, 62, 60, "a failed chunk saved with blocks");
            again.getChunk(80, 80);
            requireTerrain(again, 80, 80, "a new chunk of a reloaded world");

            // the plugin goes while a worker is in its code
            terrain.mBehaviour = Behaviour::Slow;
            again.requestChunkAsync(90, 90);
            while (terrain.mRunning == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            require(PluginGenerators::getInstance().close(plugin), "the running call was not awaited");
            require(terrain.mRunning == 0, "the plugin was closed under a running call");
            PluginGenerators::getInstance().removePlugin(plugin);
            const int calls = terrain.mCalls;
            stream(again, {{95, 95}}, std::chrono::milliseconds(200));
            require(terrain.mCalls == calls && !again.isChunkResident(95, 95), "a closed plugin was called");
            unload(host.mHost, "Sky");
            require(api.serverLoadWorld("Sky", 0, nullptr) == 0, "a world loaded without its generator");
        }
        require(WorldManager::getStoredGenerator("Sky") == "test:floor", "a refused world was changed");
    }

    // on-enable registers three generators and makes a world; 7 is a floor, 8 traps, 9 calls the server
    const char *const MODULE = R"((module
  (import "falcon:plugin/content@1.2.0" "register-generator"
    (func $register (param i32 i32 i32 i32 i32 i32 i32) (result i32)))
  (import "falcon:plugin/levels@1.2.0" "server-create-world"
    (func $create (param i32 i32 i32 i32 i32 i32 i32) (result i32)))
  (memory (export "memory") 5)
  (data (i32.const 16) "test:wasm")
  (data (i32.const 32) "test:trap")
  (data (i32.const 48) "test:call")
  (data (i32.const 64) "minecraft:stone")
  (data (i32.const 80) "WasmWorld")
  (data (i32.const 96) "TrapWorld")
  (data (i32.const 112) "CallWorld")
  (global $enabled (mut i32) (i32.const 0))
  (func $assert (param i32)
    (if (i32.eqz (local.get 0)) (then unreachable)))
  (func (export "falcon:plugin/plugin@1.2.0#on-enable") (result i32)
    (global.set $enabled (i32.const 1))
    ;; one generator-block: name, no states
    (i32.store (i32.const 200) (i32.const 64))
    (i32.store (i32.const 204) (i32.const 15))
    (call $assert (call $register (i32.const 16) (i32.const 9) (i32.const 200) (i32.const 1) (i32.const 0) (i32.const 0)
                                  (i32.const 7)))
    (call $assert (call $register (i32.const 32) (i32.const 9) (i32.const 200) (i32.const 1) (i32.const 0) (i32.const 0)
                                  (i32.const 8)))
    (call $assert (call $register (i32.const 48) (i32.const 9) (i32.const 200) (i32.const 1) (i32.const 0) (i32.const 0)
                                  (i32.const 9)))
    (drop (call $create (i32.const 80) (i32.const 9) (i32.const 0) (i32.const 0) (i32.const 0) (i32.const 16)
                        (i32.const 9)))
    (call $assert (i32.eqz (call $create (i32.const 96) (i32.const 9) (i32.const 0) (i32.const 0) (i32.const 0)
                                         (i32.const 32) (i32.const 9))))
    (call $assert (i32.eqz (call $create (i32.const 112) (i32.const 9) (i32.const 0) (i32.const 0) (i32.const 0)
                                         (i32.const 48) (i32.const 9))))
    (i32.const 1))
  (func (export "falcon:plugin/plugin@1.2.0#on-generate-chunk")
    (param $handler i32) (param $seed i64) (param $x i32) (param $z i32) (param $min-y i32) (param $height i32)
    (result i32)
    (local $column i32)
    ;; its own instance: nothing on-enable stored
    (call $assert (i32.eqz (global.get $enabled)))
    (if (i32.eq (local.get $handler) (i32.const 8)) (then unreachable))
    (if (i32.eq (local.get $handler) (i32.const 9))
      (then (drop (call $create (i32.const 80) (i32.const 9) (i32.const 0) (i32.const 0) (i32.const 0) (i32.const 16)
                                (i32.const 9)))))
    (loop $columns
      (i32.store16
        (i32.add (i32.const 65536) (i32.mul (local.get $column) (i32.mul (local.get $height) (i32.const 2))))
        (i32.const 1))
      (local.set $column (i32.add (local.get $column) (i32.const 1)))
      (br_if $columns (i32.lt_u (local.get $column) (i32.const 256))))
    (i32.store (i32.const 1024) (i32.const 1))
    (i32.store (i32.const 1028) (i32.const 65536))
    (i32.store (i32.const 1032) (i32.mul (local.get $height) (i32.const 256)))
    (i32.store (i32.const 1036) (i32.const 0))
    (i32.store (i32.const 1040) (i32.const 0))
    (i32.const 1024)))
)";

    void writePlugin(const fs::path &directory) {
        fs::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name": "Wasm", "version": "1.0.0", "runtime": "wasm", "main": "wasm.wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(MODULE, std::char_traits<char>::length(MODULE), &wasm) == nullptr,
                "the test module does not assemble");
        std::ofstream(directory / "wasm.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
    }

    void wasmGenerators(const fs::path &root) {
        const fs::path directory = root / "plugins" / "Wasm";
        writePlugin(directory);
        const fs::path worlds(WorldManager::getWorldsDirectory());
        {
            Host host("World", "", true);
            require(host.mStarted, "the server did not start with the plugin");
            const auto &plugins = PluginManager::getInstance().getPlugins();
            require(plugins.size() == 1 && plugins.front()->mEnabled, "the plugin is not enabled");
            World *world = host.handler().getWorlds().find("WasmWorld");
            require(world != nullptr, "the plugin did not make its world");
            require(!fs::exists(worlds / "TrapWorld") && !fs::exists(worlds / "CallWorld"),
                    "a generator that trapped made a world");

            Level &level = world->getOverworld();
            std::vector<std::pair<int32_t, int32_t>> view;
            for (int32_t x = 20; x < 36; ++x) {
                for (int32_t z = 20; z < 28; ++z)
                    view.emplace_back(x, z);
            }
            const auto start = std::chrono::steady_clock::now();
            stream(level, view, std::chrono::seconds(20));
            std::cout << view.size() << " wasm chunks in "
                      << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
                      << " ms\n";
            for (const auto &[x, z]: view)
                require(level.isChunkPopulated(x, z) && blockAt(level, x * 16 + 9, LevelChunk::MIN_Y, z * 16)
                                                                == "minecraft:stone",
                        "a wasm chunk is wrong");
        }
        {
            // the world is read before the plugins, and waits for them
            Host host("World", "WasmWorld", true);
            require(host.mStarted, "the server did not start again");
            World *world = host.handler().getWorlds().find("WasmWorld");
            require(world != nullptr && world->getOverworld().getGeneratorName() == "test:wasm",
                    "a world of worlds-autoload did not wait for its plugin");
        }
        fs::remove_all(directory);
        {
            Host host("World", "WasmWorld", true);
            require(host.mStarted, "a world without its generator stopped the server");
            require(host.handler().getWorlds().find("WasmWorld") == nullptr, "a world loaded without its generator");
        }
        bool started = true;
        try {
            Host host("WasmWorld", "", true);
            started = host.mStarted;
        } catch (const std::exception &) {
            started = false;
        }
        require(!started, "a default world loaded without its generator");
        require(WorldManager::getStoredGenerator("WasmWorld") == "test:wasm", "a refused world was changed");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const fs::path root = fs::temp_directory_path()
                          / ("falcon-generators-"
                             + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        fs::create_directories(root);
        ServerPaths::setRoot(root);
        nativeGenerators();
        wasmGenerators(root);
        std::cout << "plugin generator checks passed\n";
    } catch (const std::exception &error) {
        std::cout << "plugin generator regression: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    return result;
}

// FalconItemSaveBench <columns> <items> <ticks>: one autosave per tick, report in the current directory
#include "Core/Event/EventBus.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerHost.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    if (argc != 4) {
        std::fprintf(stderr, "usage: FalconItemSaveBench <columns> <items> <ticks>\n");
        return 1;
    }

    const auto root = fs::temp_directory_path()
                      / ("falcon-item-save-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        const int columns = std::stoi(argv[1]);
        const int items = std::stoi(argv[2]);
        const int ticks = std::stoi(argv[3]);
        if (columns < 1 || columns > 65536 || items < 0 || items > columns * 64 || ticks < 1 || ticks > 1000)
            throw std::runtime_error("expected 1-65536 columns, 0-64 stacks per column and 1-1000 ticks");

        int saves = 0;
        ServerHost host;
        if (!fs::create_directory(root) || !host.acquire())
            throw std::runtime_error("could not create fixture");
        ServerPaths::setRoot(root);
        ServerHostOptions options;
        options.bindAddress = "127.0.0.1";
        options.portOverride = 0;
        options.plugins = false;
        options.properties = {{"level-seed", "1"}, {"max-threads", "1"}, {"online-mode", "false"},
                              {"autosave-interval", "1"}, {"auto-compaction-interval", "0"}};
        if (!host.start(options))
            throw std::runtime_error("could not start host");
        auto &owner = host.getHandler();
        auto &level = owner.getLevel();
        host.tick();

        // actor columns only: keep terrain generation and item physics out of the save workload
        auto &loaded = owner.getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
        for (int i = 0; i < columns; ++i)
            loaded.insert(ChunkStreamHandler::packChunk(100 + i % 256, 100 + i / 256));
        const auto stack = owner.createItemStack("minecraft:stone", 64);
        for (int i = 0; i < items; ++i) {
            const int column = i % columns;
            const int slot = i / columns;
            const float x = (100 + column % 256) * 16 + (slot % 8) * 2 + 0.5f;
            const float z = (100 + column / 256) * 16 + (slot / 8) * 2 + 0.5f;
            if (owner.dropItem(level, Vector3f(x, 100.0f, z), stack, Vector3f(), 0) == nullptr)
                throw std::runtime_error("could not drop item");
        }

        constexpr int warmup = 5;
        for (int i = 0; i < warmup; ++i)
            host.tick();
        auto &worldSave = owner.getEventBus().after().mWorldSave;
        const auto subscription = worldSave.subscribe([&saves](WorldSaveAfterEvent &) { ++saves; });
        owner.executeConsoleCommand("profiler on");
        for (int i = 0; i < ticks; ++i)
            host.tick();
        worldSave.unsubscribe(subscription);
        if (saves != ticks || level.getSaveFailureCount() != 0)
            throw std::runtime_error("missing or failed autosave");
        if (owner.getProfiler().getSampleCount() != (size_t) ticks || loaded.size() != (size_t) columns
            || owner.getItemEntities().size() != (size_t) items)
            throw std::runtime_error("workload changed during measurement");
        owner.executeConsoleCommand("profiler off");

        for (int i = 0; i < columns; ++i) {
            const auto saved = level.loadEntities(100 + i % 256, 100 + i / 256);
            if (saved.size() != (size_t) (items / columns + (i < items % columns)))
                throw std::runtime_error("wrong number of saved items");
            for (const auto &item: saved) {
                // the save precedes the item tick
                if (item.getShort("Age", -1) != ticks + warmup - 1)
                    throw std::runtime_error("stale item on disk");
            }
        }
        host.stop();
        for (const auto &file: fs::directory_iterator(root / "profiler")) {
            const auto report = fs::current_path() / (root.filename().string() + ".html");
            fs::copy_file(file.path(), report);
            std::printf("columns=%d items=%d ticks=%d report=%s\n", columns, items, ticks, report.string().c_str());
        }
        fs::remove_all(root);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s (%s)\n", error.what(), root.string().c_str());
        return 1;
    }
}

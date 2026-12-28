#include "Core/Event/EventBus.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/DynamicPropertyValue.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/Storage/SaveJournal.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

class LevelPersistenceProbe {
public:
    static void useFlatGenerator(Level &level) {
        level.mGenerator = DimensionFactory::createGenerator(DimensionType::Overworld, 1,
                                                             DimensionFactory::GeneratorType::Flat);
    }

    static bool saveColumn(Level &level, int32_t x) {
        LevelChunk chunk(x, 0);
        chunk.setPopulated(true);
        return level.mStorage.saveChunk(chunk);
    }

    static size_t outstanding(const Level &level) {
        return level.mChunkWorker->getOutstandingGenerationCount();
    }

    static void completeGeneratedColumn(Level &level, int32_t x, bool replaces) {
        ChunkLoadResult result;
        result.mX = x;
        result.mChunk = std::make_unique<LevelChunk>(x, 0);
        result.mChunk->setPopulated(true);
        result.mGenerated = true;
        result.mReplacesResident = replaces;
        level.mCompletedChunks.push_back(std::move(result));
    }
};

class ServerTickProbe {
public:
    static void stop(ServerNetworkHandler &owner) {
        owner.mIsListening = true;
        owner.stopServerListening();
    }

    static void unload(ServerNetworkHandler &owner, World &world) {
        const std::string name = world.getName();
        owner._unloadWorldNow(world.getId(), name);
    }
};

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void chunkEvents(ServerNetworkHandler &owner) {
        Level &level = owner.getLevel();
        level.setOwner(&owner);
        LevelPersistenceProbe::useFlatGenerator(level);
        require(LevelPersistenceProbe::saveColumn(level, 4) && LevelPersistenceProbe::saveColumn(level, 5),
                "could not seed stored chunk fixtures");

        auto &after = owner.getEventBus().after();
        const auto main = std::this_thread::get_id();
        std::vector<std::pair<int32_t, bool>> loaded;
        std::vector<int32_t> populated;
        const auto load = after.mChunkLoad.subscribe([&](ChunkAfterEvent &event) {
            require(&event.mLevel == &level && event.mChunkZ == 0 && std::this_thread::get_id() == main,
                    "chunk load had the wrong level, coordinates or thread");
            require(level.isChunkResident(event.mChunkX, event.mChunkZ), "chunk load ran before insertion");
            loaded.emplace_back(event.mChunkX, event.mGenerated);
            if (event.mChunkX == 1) {
                level.dropChunk(1, 0);
                require(level.isChunkResident(1, 0), "the callback removed a borrowed synchronous column");
                level.getChunk(1, 0);
                level.generateTerrainChunk(2, 0);
            } else if (event.mChunkX == 5) {
                level.dropChunk(5, 0);
                level.drainCompletedChunks();
            } else if (event.mChunkX == 6 && event.mGenerated) {
                level.dropChunk(6, 0);
                LevelChunk replacement(6, 0);
                replacement.setPopulated(true);
                level.insertChunk(std::move(replacement));
            }
        });
        const auto populate = after.mChunkPopulate.subscribe([&](ChunkAfterEvent &event) {
            require(!loaded.empty(), "populate emitted before a load notification");
            populated.push_back(event.mChunkX);
        });

        LevelChunk &chunk = level.getChunk(1, 0);
        require(&chunk == level.peekChunkPtr(1, 0), "the callback invalidated the synchronous result");
        level.getChunk(1, 0);
        level.insertChunk(LevelChunk(3, 0));
        level.insertChunk(LevelChunk(3, 0));

        level.startWorkers(1);
        level.requestChunkAsync(4, 0);
        level.getChunk(4, 0);
        level.requestChunkAsync(5, 0);
        require(level.isChunkRequested(5, 0), "the async load was never queued");
        for (int attempt = 0; attempt < 5000 && LevelPersistenceProbe::outstanding(level) != 0; ++attempt) {
            level.drainCompletedChunks();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(LevelPersistenceProbe::outstanding(level) == 0, "the worker fixture did not drain");
        LevelPersistenceProbe::completeGeneratedColumn(level, 3, true);
        LevelPersistenceProbe::completeGeneratedColumn(level, 6, false);
        level.drainCompletedChunks();

        const std::vector<std::pair<int32_t, bool>> expected{
                {1, true}, {2, true}, {3, false}, {4, false}, {5, false}, {6, true}, {6, false}};
        require(loaded == expected,
                "load repeated, missed an insertion or mislabeled its source");
        require(populated == std::vector<int32_t>{2, 1, 3}, "populate notifications did not follow their loads");
        require(!level.isChunkResident(5, 0), "recursive drain reinstalled the removed worker chunk");
        after.mChunkPopulate.unsubscribe(populate);
        after.mChunkLoad.unsubscribe(load);
    }

    void inventoryEvents(ServerNetworkHandler &owner) {
        Level &level = owner.getLevel();
        const Vector3i position(4, 100, 4);
        level.insertChunk(LevelChunk(0, 0));
        level.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
        auto &chest = level.getBlockActors().getOrCreate<ChestBlockActor>(position);

        const NetworkIdentifier id;
        ServerPlayer player(id, 7001);
        player.moveToLevel(level);
        player.setPosition(Vector3f(4.5f, 100.0f, 3.5f));
        InventoryManager &manager = player.getInventoryManager();
        manager.attach(&player, &owner);
        auto &before = owner.getEventBus().before().mBlockContainerOpen;
        auto &after = owner.getEventBus().after().mBlockContainerClose;
        int closes = 0;
        const auto close = after.subscribe([&](BlockContainerCloseAfterEvent &event) {
            require(&event.mPlayer == &player && &event.mLevel == &level && event.mBlockPosition == position,
                    "the close payload named the wrong block or player");
            require(!manager.isContainerOpen() && chest.getViewerCount() == 0, "close preceded window teardown");
            ++closes;
            manager.closeAllWindows();
        });
        require(!before.hasSubscribers() && manager.onClientOpenChest(position), "close-only chest did not open");
        const int window = manager.getCurrentWindowId();
        ContainerClosePacket packet;
        packet.mWindowId = (int8_t) (window + 1);
        InventoryHandler::handleContainerClose(owner, player, packet);
        require(closes == 0 && manager.isContainerOpen(), "a close for another window announced a chest close");
        packet.mWindowId = (int8_t) window;
        InventoryHandler::handleContainerClose(owner, player, packet);
        InventoryHandler::handleContainerClose(owner, player, packet);
        require(closes == 1, "close-only handler missed the chest or received a duplicate");

        const auto veto = before.subscribe([&](BlockContainerOpenBeforeEvent &event) {
            require(!manager.onClientOpenChest(position), "a listener opened a second window during the veto");
            event.setCancelled(true);
        });
        require(!manager.onClientOpenChest(position), "the open veto did not prevent the window");
        manager.closeAllWindows();
        require(closes == 1, "the cancelled open produced a close");
        before.unsubscribe(veto);
        after.unsubscribe(close);

        LoadedPlugin plugin;
        plugin.mEnabled = true;
        const auto &api = PluginServerApi::get();
        int nativeCloses = 0;
        const auto native = api.subscribe(
                PluginManager::toHandle(plugin), FALCON_EVENT_INVENTORY_CLOSE, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const auto &api = PluginServerApi::get();
                    const FalconBlockPos at = api.eventBlockPosition(event);
                    if (at.x == 4 && at.y == 100 && at.z == 4 && !api.eventIsCancellable(event)
                        && std::string(api.eventBlockName(event)) == "minecraft:chest")
                        ++*static_cast<int *>(data);
                }, &nativeCloses);
        require(native != 0 && !before.hasSubscribers() && manager.onClientOpenChest(position),
                "a native close subscription armed the open signal or missed the window");
        const int serverWindow = manager.getCurrentWindowId();
        manager.onCurrentWindowRemove();
        require(nativeCloses == 1 && !manager.isContainerOpen(), "server close did not notify before client confirmation");
        manager.onClientRemoveWindow(serverWindow);
        require(nativeCloses == 1, "client confirmation emitted the server close again");

        const auto nativeOpen = api.subscribe(
                PluginManager::toHandle(plugin), FALCON_EVENT_INVENTORY_OPEN, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *) { PluginServerApi::get().eventSetCancelled(event, 1); }, nullptr);
        require(nativeOpen != 0 && !manager.onClientOpenChest(position) && nativeCloses == 1,
                "the native open veto failed or produced a paired close");
        api.unsubscribe(nativeOpen);

        require(manager.openContainer(ContainerType::StructureEditor, position), "the block editor failed to open");
        const int editor = manager.getCurrentWindowId();
        manager.onClientRemoveWindow(editor + 1);
        require(nativeCloses == 1, "an unrelated window closed the block editor");
        manager.onClientRemoveWindow(editor);
        require(nativeCloses == 2, "the native close listener missed the block editor");
        api.unsubscribe(native);
    }

    void saveEvents(ServerNetworkHandler &owner, const std::string &worldsDirectory) {
        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        auto &signal = owner.getEventBus().after().mWorldSave;
        int saves = 0;
        int otherSaves = 0;
        bool rejectedNestedSave = false;
        const auto subscription = signal.subscribe([&](WorldSaveAfterEvent &event) {
            if (&event.mWorld != &world) {
                ++otherSaves;
                return;
            }
            ++saves;
            auto &value = owner.getWorldDynamicProperties()["test:checkpoint"];
            value.mType = DynamicPropertyValue::Type::String;
            value.mString = std::to_string(saves);
            if (saves == 1) {
                try {
                    owner.autoSave(true);
                } catch (const std::runtime_error &) {
                    rejectedNestedSave = true;
                }
            }
        });

        const auto savedValue = [&] {
            owner.getWorldDynamicProperties().clear();
            owner.loadWorldDynamicProperties();
            return owner.getWorldDynamicProperties().at("test:checkpoint").mString;
        };
        owner.saveCheckpoint({}, true);
        require(saves == 1 && rejectedNestedSave && savedValue() == "1",
                "a checkpoint missed the before-write notification or allowed a nested save");
        owner.autoSave(true);
        require(saves == 2 && savedValue() == "2", "autosave emitted twice or missed the listener's changes");

        World &other = owner.getWorlds().add("Save event unload", 2, 1);
        const uint32_t otherId = other.getId();
        other.getOverworld().setSpawnPosition(Vector3i(0, 64, 0));
        require(other.getOverworld().openStorage(worldsDirectory), "could not open the unload fixture");
        ServerTickProbe::unload(owner, other);
        require(otherSaves == 1 && saves == 2 && owner.getWorlds().find(otherId) == nullptr,
                "unloading a world did not notify only the world being written");

        ServerTickProbe::stop(owner);
        require(saves == 3 && !level.isStorageOpen(), "shutdown missed the final save or notified twice");
        require(level.openStorage(worldsDirectory) && savedValue() == "3",
                "the final checkpoint missed the listener's changes");
        level.closeStorage();
        signal.unsubscribe(subscription);
    }

    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Plugin lifecycle events", "", 1);
        const std::string worldsDirectory = (directory / "worlds").string();
        owner.getLevel().setSpawnPosition(Vector3i(0, 64, 0));
        require(owner.getLevel().openStorage(worldsDirectory), "could not open the test world");
        chunkEvents(owner);
        inventoryEvents(owner);
        saveEvents(owner, worldsDirectory);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-plugin-lifecycle-events-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Plugin lifecycle events regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

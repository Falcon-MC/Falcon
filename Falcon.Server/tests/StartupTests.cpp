#include "World/Level/Block/BlockPaletteRegistry.h"
#include "BlockPaletteNbt.h"
#include "Core/Archive/Gzip.h"
#include "Core/NBT/NbtIo.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/Level.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "SaveJournalProbe.h"
#include "World/Level/Storage/SaveJournal.h"
#include "World/Level/World.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_map>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool samePosition(const Vector3i &left, const Vector3i &right) {
        return left.x == right.x && left.y == right.y && left.z == right.z;
    }

    void checkPalette() {
        std::string bytes;
        require(Gzip::decompress(std::string((const char *) FalconBlockPaletteData::kBlockPaletteNbt,
                                             FalconBlockPaletteData::kBlockPaletteNbtSize),
                                 bytes),
                "Could not decompress reference palette");
        ReadOnlyBinaryStream stream(bytes);
        EncodingSettings settings;
        settings.mMaxListSize = 65536;
        stream.setEncodingSettings(settings);
        const Tag reference = NbtIo::readTag(stream, NbtVariant::BigEndian);
        const Tag *blocks = reference.get("blocks");
        require(blocks != nullptr, "Reference palette has no blocks");

        const BlockPaletteRegistry &registry = BlockPaletteRegistry::getInstance();
        require(registry.isLoaded(), "Registry did not load");
        std::unordered_map<std::string, size_t> counts;
        std::vector<std::string> names;
        for (const Tag &entry: blocks->getList()) {
            const Tag *name = entry.get("name");
            const Tag *states = entry.get("states");
            if (name == nullptr || states == nullptr)
                continue;
            const std::string &identifier = name->asString();
            size_t &index = counts[identifier];
            const std::vector<Tag> *permutations = registry.getPermutations(identifier);
            require(permutations != nullptr && index < permutations->size(), "Missing block permutation");
            require((*permutations)[index] == *states, "Block permutation changed");
            if (index++ == 0) {
                names.push_back(identifier);
                const Tag *defaults = registry.getDefaultStates(identifier);
                require(defaults != nullptr && *defaults == *states, "Default block states changed");
                const Tag *networkId = entry.get("network_id");
                if (networkId != nullptr) {
                    int32_t id = 0;
                    require(registry.getDefaultNetworkId(identifier, id) && id == networkId->asInt(),
                            "Default network id changed");
                }
            }
        }
        require(registry.getBlockNames() == names, "Block order or count changed");
        for (const auto &entry: counts)
            require(registry.getPermutations(entry.first)->size() == entry.second, "Extra block permutations");
    }

    void checkPreopenedStorage(const std::filesystem::path &directory) {
        Tag saved = Tag::ofCompound();
        saved.put("value", Tag::ofInt(42));
        LevelStorage::preopen(directory.string(), "Preopened");
        {
            LevelStorage adopted;
            require(adopted.open(directory.string(), "Preopened"), "Could not adopt the preopened database");
            require(adopted.saveSavedData("check", saved), "Preopened database is not writable");
        }

        // another level leaves the preopened one alone; discarding it releases the lock
        LevelStorage::preopen(directory.string(), "Preopened");
        {
            LevelStorage other;
            require(other.open(directory.string(), "Other"), "Preopening blocked another level");
        }
        LevelStorage::discardPreopened();
        LevelStorage reopened;
        require(reopened.open(directory.string(), "Preopened"), "Discarded database kept its lock");
        Tag loaded;
        require(reopened.loadSavedData("check", loaded) && loaded == saved, "Preopened database lost its data");
    }

    Tag unknownBlockActor(const char *id, const Vector3i &position) {
        Tag data = Tag::ofCompound();
        data.putString("id", id);
        data.putInt("x", position.x);
        data.putInt("y", position.y);
        data.putInt("z", position.z);
        data.putByte("isMovable", 1);
        return data;
    }

    void checkEntitySaveBatch(const std::filesystem::path &directory) {
        LevelStorage storage;
        require(storage.open(directory.string(), "ActorSaveBatch"), "Could not open actor batch storage");
        const Tag blockActor = unknownBlockActor("Chest", Vector3i(1, 100, 1));
        Tag item = Tag::ofCompound();
        item.putString("identifier", "minecraft:item");
        item.putLong("UniqueID", 218);

        require(storage.beginBatch(), "Could not begin the actor save batch");
        require(storage.saveBlockEntities(0, 0, {blockActor}) && storage.saveEntities(0, 0, {item}),
                "Could not stage an actor save");
        storage.discardBatch();
        require(storage.loadBlockEntities(0, 0).empty() && storage.loadEntities(0, 0).empty(),
                "Abandoning a save published some of its data");

        require(storage.beginBatch(), "Could not begin the actor save batch");
        require(storage.saveBlockEntities(0, 0, {blockActor}) && storage.saveEntities(0, 0, {item})
                    && storage.commitBatch(),
                "Could not commit an actor save");
        require(storage.loadBlockEntities(0, 0).size() == 1 && storage.loadEntities(0, 0).size() == 1,
                "The actor save did not publish both records");
        require(storage.eraseEntities({218}) && storage.loadEntities(0, 0).empty(),
                "A saved item remained visible after its deletion was committed");
    }

    void checkInterruptedSave(const std::filesystem::path &directory) {
        const auto previous = ServerPaths::getRoot();
        ServerPaths::setRoot(directory);
        const auto blocked = directory / "players" / "accounts" / "123.dat.tmp";
        PlayerDataProvider players(ServerPaths::file("players"));
        Tag player = Tag::ofCompound();
        player.putString(PlayerDataProvider::TAG_OWNER_XUID, "123");
        player.putInt("count", 2);
        Tag chest = unknownBlockActor("Chest", Vector3i(1, 100, 1));
        chest.putInt("count", 3);
        Tag item = Tag::ofCompound();
        item.putString("identifier", "minecraft:item");
        item.putLong("UniqueID", 218);
        item.putInt("count", 1);

        {
            LevelStorage world;
            LevelStorage nether;
            require(world.open(ServerPaths::file("worlds"), "Economy") && nether.attach(world, 1),
                    "Could not open checkpoint world");
            require(world.saveBlockEntities(0, 0, {chest}), "Could not seed an old chest");
            SaveTransaction save;
            require(world.beginBatch() && world.saveBlockEntities(0, 0, {}) && world.saveEntities(0, 0, {item})
                            && world.saveBlockEntities(2, 0, {chest}) && world.commitBatch(&save),
                    "Could not stage ground items and a chest removal");
            require(nether.beginBatch() && nether.saveBlockEntities(0, 0, {chest}) && nether.commitBatch(&save),
                    "Could not stage another dimension");
            require(players.claimData("Alex", "123") && players.savePlayerData("Alex", "123", player, &save),
                    "Could not stage player");
            save.mPluginChanges["balance"] = "75";
            require(world.loadEntities(0, 0).empty() && world.loadBlockEntities(0, 0).size() == 1,
                    "Uncommitted world data became visible");
            std::filesystem::create_directory(blocked);
            SaveJournal journal;
            bool failed = false;
            try {
                journal.commit(std::move(save), true);
            } catch (const std::exception &) {
                failed = true;
            }
            require(failed && world.loadEntities(0, 0).size() == 1, "Save did not stop between the world and player");
            Tag missing;
            require(!players.loadPlayerData("Alex", "123", missing), "Blocked player file was written");
            // the world goes on while the player files are written
            require(world.loadBlockEntities(2, 0).size() == 1 && world.saveBlockEntities(2, 0, {}),
                    "Could not empty a saved chest before the crash");
        }
        std::filesystem::remove(blocked);
        SaveJournal::recover();
        {
            LevelStorage world;
            LevelStorage nether;
            require(world.open(ServerPaths::file("worlds"), "Economy") && nether.attach(world, 1),
                    "Could not reopen checkpoint world");
            Tag loaded;
            require(players.loadPlayerData("Alex", "123", loaded) && loaded == player, "Player was not recovered");
            require(world.loadBlockEntities(0, 0).empty() && world.loadEntities(0, 0) == std::vector<Tag>{item}
                            && nether.loadBlockEntities(0, 0) == std::vector<Tag>{chest},
                    "Recovery changed the ground items or containers");
            require(world.loadBlockEntities(2, 0).empty(), "Recovery put back a chest emptied after its save");
            SaveJournal journal;
            require(journal.read("balance") == "75", "Missing plugin balance after recovery");
            SaveTransaction next;
            player.putInt("count", 3);
            require(players.savePlayerData("Alex", "123", player, &next), "Could not stage the next player save");
            next.mPluginChanges["balance"] = std::nullopt;
            journal.commit(std::move(next), false);
            require(players.loadPlayerData("Alex", "123", loaded) && loaded == player, "Read overtook async save");
            journal.finish();
        }
        SaveJournal::recover();
        SaveJournal journal;
        Tag loaded;
        require(!journal.read("balance") && players.loadPlayerData("Alex", "123", loaded) && loaded == player,
                "A second recovery replayed an old checkpoint");
        ServerPaths::setRoot(previous);
    }

    // a save the disk is slow to take: what it holds is read from memory, before and after it is written
    void checkReadsDuringSave(const std::filesystem::path &directory, bool journaled) {
        const auto previous = ServerPaths::getRoot();
        ServerPaths::setRoot(directory);
        {
            LevelStorage world;
            require(world.open(ServerPaths::file("worlds"), "Slow"), "Could not open the world");
            const Tag chest = unknownBlockActor("Chest", Vector3i(1, 100, 1));
            Tag item = Tag::ofCompound();
            item.putString("identifier", "minecraft:item");
            item.putLong("UniqueID", 501);
            Tag gone = item;
            gone.putLong("UniqueID", 502);
            require(world.saveBlockEntities(0, 0, {}) && world.saveBlockEntities(1, 0, {chest})
                            && world.saveBlockEntities(2, 0, {chest}) && world.saveEntities(0, 0, {})
                            && world.saveEntities(1, 0, {gone}),
                    "Could not seed the world");
            PlayerDataProvider players(ServerPaths::file("players"));
            require(players.claimData("Slow", "789"), "Could not claim a player");
            Tag player = Tag::ofCompound();
            player.putString(PlayerDataProvider::TAG_OWNER_XUID, "789");
            player.putInt("count", 1);

            SaveTransaction transaction;
            require(world.beginBatch() && world.saveBlockEntities(0, 0, {chest}) && world.saveBlockEntities(1, 0, {})
                            && world.saveEntities(0, 0, {item}) && world.saveEntities(1, 0, {})
                            && world.commitBatch(&transaction)
                            && players.savePlayerData("Slow", "789", player, &transaction),
                    "Could not stage a save");
            SaveJournal journal;
            const auto read = [&](const std::string &when) {
                Tag loaded;
                require(world.loadBlockEntities(0, 0).size() == 1 && world.loadBlockEntities(1, 0).empty()
                                && world.loadBlockEntities(2, 0).size() == 1,
                        ("Wrong containers " + when).c_str());
                require(world.loadEntities(0, 0) == std::vector<Tag>{item} && world.loadEntities(1, 0).empty()
                                && world.hasEntity(501),
                        ("Wrong entities " + when).c_str());
                require(players.claimData("Slow", "789")
                                && players.loadPlayerData("Slow", "789", loaded) && loaded == player,
                        ("Wrong player " + when).c_str());
            };
            {
                const SaveJournalProbe slow;
                journal.commit(std::move(transaction), false, journaled);
                read("during the save");
                require(SaveJournal::isWritingWorlds() && !slow.expired(), "A read waited for the disk");
            }
            journal.finish();
            read("after the save");
        }
        ServerPaths::setRoot(previous);
    }

    void checkSaveWithoutJournal(const std::filesystem::path &directory) {
        PropertiesSettings settings;
        require(settings.getSaveJournal(), "The save journal is off by default");
        settings.setProperty("save-journal", "false");
        require(!settings.getSaveJournal(), "The save journal cannot be turned off");

        const auto previous = ServerPaths::getRoot();
        ServerPaths::setRoot(directory);
        const auto blocked = directory / "players" / "accounts" / "456.dat.tmp";
        PlayerDataProvider players(ServerPaths::file("players"));
        require(players.claimData("Steve", "456"), "Could not claim a player");
        Tag player = Tag::ofCompound();
        player.putString(PlayerDataProvider::TAG_OWNER_XUID, "456");
        player.putInt("count", 1);
        const Tag chest = unknownBlockActor("Chest", Vector3i(1, 100, 1));
        Tag loaded;

        // returns whether the save went through
        const auto save = [&](int32_t chunkX, bool plugin) {
            LevelStorage world;
            require(world.open(ServerPaths::file("worlds"), "Direct"), "Could not open the world");
            SaveTransaction transaction;
            require(world.beginBatch() && world.saveBlockEntities(chunkX, 0, {chest})
                            && world.commitBatch(&transaction)
                            && players.savePlayerData("Steve", "456", player, &transaction),
                    "Could not stage a save");
            if (plugin)
                transaction.mPluginChanges["direct"] = "1";
            SaveJournal journal;
            try {
                journal.commit(std::move(transaction), true, false);
            } catch (const std::exception &) {
                return false;
            }
            return world.loadBlockEntities(chunkX, 0).size() == 1;
        };

        require(save(0, false) && players.loadPlayerData("Steve", "456", loaded) && loaded == player,
                "A save without the journal did not write the world and the player");

        const Tag before = player;
        player.putInt("count", 2);
        std::filesystem::create_directory(blocked);
        require(!save(2, false), "A blocked player file did not fail the save");
        std::filesystem::remove(blocked);
        SaveJournal::recover();
        require(players.loadPlayerData("Steve", "456", loaded) && loaded == before,
                "A save without the journal was recovered from it");

        std::filesystem::create_directory(blocked);
        require(!save(4, true), "A blocked player file did not fail the plugin save");
        std::filesystem::remove(blocked);
        SaveJournal::recover();
        require(players.loadPlayerData("Steve", "456", loaded) && loaded == player
                        && SaveJournal().read("direct") == "1",
                "A plugin transaction skipped the journal");
        ServerPaths::setRoot(previous);
    }

    const Tag *savedAt(const std::vector<Tag> &saved, const Vector3i &position) {
        for (const Tag &data: saved) {
            if (data.getInt("x") == position.x && data.getInt("y") == position.y && data.getInt("z") == position.z)
                return &data;
        }
        return nullptr;
    }

    void checkUnknownBlockActors(const std::filesystem::path &directory) {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);
        const Vector3i spawnerPosition(1, 70, 1);
        const Vector3i comparatorPosition(2, 70, 2);

        Tag spawner = unknownBlockActor("NetherReactor", spawnerPosition);
        spawner.putByte("IsInitialized", 1);
        spawner.putShort("Progress", 0);
        spawner.putByte("HasFinished", 0);
        Tag comparator = unknownBlockActor("Comparator", comparatorPosition);
        comparator.putInt("OutputSignal", 7);

        Level level("BlockActors", 4, 12345);
        require(level.openStorage(directory.string()), "Could not create block actor world");
        level.getChunk(0, 0);
        level.setBlockState(spawnerPosition.x, spawnerPosition.y, spawnerPosition.z,
                            VanillaBlocks::NETHERREACTOR().toBlockState());
        level.setBlockState(comparatorPosition.x, comparatorPosition.y, comparatorPosition.z,
                            VanillaBlocks::UNPOWERED_COMPARATOR().toBlockState());
        level.saveBlockEntities(0, 0, {spawner, comparator});

        BlockActorStore &store = level.getBlockActors();
        store.loadChunk(0, 0, level.loadBlockEntities(0, 0), context);
        require(store.find(spawnerPosition) == nullptr, "A block actor of no class got one");
        std::vector<Tag> saved = store.saveChunk(0, 0);
        require(saved.size() == 2, "A block actor of no class was dropped on save");
        require(savedAt(saved, spawnerPosition) != nullptr && *savedAt(saved, spawnerPosition) == spawner,
                "The spawner was not saved back untouched");
        require(savedAt(saved, comparatorPosition) != nullptr && *savedAt(saved, comparatorPosition) == comparator,
                "The comparator was not saved back untouched");
        require(!store.encodeChunkNetwork(0, 0).empty(), "A block actor of no class is not sent");

        level.saveBlockEntities(0, 0, saved);
        store.unloadChunk(0, 0);
        store.loadChunk(0, 0, level.loadBlockEntities(0, 0), context);
        require(store.saveChunk(0, 0).size() == 2, "A block actor of no class did not survive a reload");

        level.setBlockState(comparatorPosition.x, comparatorPosition.y, comparatorPosition.z,
                            VanillaBlocks::AIR().toBlockState());
        saved = store.saveChunk(0, 0);
        require(saved.size() == 1 && savedAt(saved, spawnerPosition) != nullptr,
                "A replaced block kept its unknown block actor");
        level.closeStorage();
    }

    void checkBlockActorChunks() {
        Level level("ChunkIndex", 4, 12345);
        BlockActorStore &store = level.getBlockActors();
        const Vector3i negative(-17, 70, -1);
        const Vector3i positive(33, -40, 47);
        store.getOrCreate<ChestBlockActor>(negative);
        store.getOrCreate<ChestBlockActor>(positive);
        require(store.saveChunk(-2, -1).size() == 1 && store.saveChunk(2, 2).size() == 1,
                "A block actor was not found in its chunk");
        require(store.saveChunk(-1, -1).empty() && store.saveChunk(0, 0).empty(),
                "A block actor was found in another chunk");
        require(!store.encodeSubChunkNetwork(2, -3, 2).empty() && store.encodeSubChunkNetwork(2, 4, 2).empty(),
                "A block actor was sent with the wrong sub-chunk");
        require(store.take(negative) != nullptr && store.saveChunk(-2, -1).empty(),
                "A taken block actor stayed in its chunk");
        store.unloadChunk(2, 2);
        require(store.find(positive) == nullptr && store.saveChunk(2, 2).empty(),
                "Unloading a chunk kept its block actors");
    }

    bool isOverWater(Level &level, const Vector3i &place) {
        return LiquidView(level.getBlockState(place.x, place.y - 1, place.z)).isWater()
               || LiquidView(level.getBlockState(place.x, place.y, place.z)).isWater();
    }

    // these seeds started on the water when the biome alone chose the place
    void checkDrySpawn(const std::filesystem::path &directory, int64_t seed, const Vector3i &onWater) {
        Level level("Spawn " + std::to_string(seed), 4, seed);
        require(level.openStorage(directory.string()), "Could not create a world to start in");

        const Vector3i spawn = level.getSpawnPosition();
        require(level.isStandable(spawn.x, spawn.y, spawn.z), "The spawn of a new world has no room");
        require(!isOverWater(level, spawn), "A new world starts on the water");

        require(isOverWater(level, onWater), "The test's place is not on the water any more");
        level.setSpawnPosition(onWater);
        const Vector3f settled = level.getSpawnPositionForPlayer();
        const Vector3i ground((int32_t) std::floor(settled.x), (int32_t) std::floor(settled.y),
                              (int32_t) std::floor(settled.z));
        require(level.isStandable(ground.x, ground.y, ground.z), "A player starts where there is no room");
        require(!isOverWater(level, ground), "A player starts on the water next to dry ground");
        require(samePosition(level.getSpawnPosition(), onWater), "Looking for dry ground moved the spawn");
        level.closeStorage();
    }

    void checkDimensions(const std::filesystem::path &directory, int64_t seed) {
        World world(7, "World", 4, seed);
        require(world.open(directory.string(), 1, Level::PacketBroadcaster(), nullptr), "Could not open world");
        for (Level *level: world.getLevels()) {
            require(level->getSeed() == 12345, "Dimension did not retain the saved world seed");
            require(level->getWorldId() == 7, "Dimension lost its world id");
            require(&level->getGameRules() == &world.getOverworld().getGameRules(), "Game rules are not shared");
        }
        world.close();
    }

    void checkTickingAreas(const std::filesystem::path &directory) {
        TickingArea area = TickingArea::box(Vector3i(0, 0, 0), Vector3i(15, 0, 15));
        area.mName = "stored";
        area.mPreload = true;
        {
            World world(8, "TickingAreas", 4, 12345);
            require(world.open(directory.string(), 1, Level::PacketBroadcaster(), nullptr), "Could not open world");
            const size_t loaded = world.getOverworld().getLoadedChunkCount();
            world.getTickingAreas().add(world, area);
            require(world.getOverworld().getLoadedChunkCount() == loaded,
                    "A ticking area added before the packs read a chunk");
            world.close();
        }
        World world(8, "TickingAreas", 4, 12345);
        require(world.open(directory.string(), 1, Level::PacketBroadcaster(), nullptr), "Could not reopen world");
        // a plugin adds its area again when it finds none of that name
        require(world.getTickingAreas().hasName("stored") && world.getTickingAreas().getAreas().size() == 1,
                "A stored ticking area is not listed before the packs");
        require(world.getOverworld().getLoadedChunkCount() == 0, "A stored ticking area read a chunk before the packs");
        world.attachTickingAreas();
        require(world.getOverworld().getLoadedChunkCount() == 1, "A stored ticking area did not load its chunk");
        auto &areas = world.getTickingAreas();
        areas.load(world);
        std::vector<int64_t> columns;
        areas.appendColumns(DimensionType::Overworld, columns);
        require(columns.empty(), "A reloaded area was already active before attachment");
        world.attachTickingAreas();
        areas.appendColumns(DimensionType::Overworld, columns);
        require(columns.size() == 1, "A reloaded area did not become active again");
        world.close();
    }

    void checkGenerator(const std::filesystem::path &directory, const std::string &name, const int32_t *stored,
                        int32_t expected) {
        const auto root = directory / name;
        Tag data = Tag::ofCompound();
        data.putString("LevelName", name);
        data.putLong("RandomSeed", 12345);
        if (stored != nullptr)
            data.putInt("Generator", *stored);
        BinaryStream body;
        NbtIo::writeTag(body, data, NbtVariant::LittleEndian);
        BinaryStream file;
        file.putLInt(10);
        file.putLInt((uint32_t) body.getBuffer().size());
        file.put(body.getBuffer());
        std::filesystem::create_directories(root);
        std::ofstream(root / "level.dat", std::ios::binary) << file.getBuffer();

        Level level(name, 4, 12345);
        require(level.openStorage(directory.string()), "Could not open a world for its generator");
        level.closeStorage();

        LevelStorage storage;
        require(storage.open(directory.string(), name), "Could not inspect the generator of a world");
        Tag saved;
        require(storage.readLevelDat(saved) && saved.getInt("Generator", -1) == expected,
                "The rewritten level.dat holds the wrong generator");
    }

    // the game hides the blocks outside y 0 to 127 of a world whose level.dat names no generator
    void checkGenerators(const std::filesystem::path &directory) {
        const int32_t old = 0;
        const int32_t flat = 2;
        checkGenerator(directory, "GeneratorMissing", nullptr, 1);
        checkGenerator(directory, "GeneratorOld", &old, old);
        checkGenerator(directory, "GeneratorFlat", &flat, flat);
    }
}

int main() {
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-startup-test-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        BiomeChunkGenDataRegistry::initialize();
        BlockPaletteRegistry::getInstance().initialize();
        checkPalette();

        Vector3i generatedSpawn;
        {
            Level first("World", 4, 12345);
            require(first.openStorage(directory.string()), "Could not create world");
            generatedSpawn = first.getSpawnPosition();
            require(generatedSpawn.y != Level::UNSET_SPAWN_Y, "Initial spawn was not found");
            require(first.isStandable(generatedSpawn.x, generatedSpawn.y, generatedSpawn.z), "Initial spawn is unsafe");
            first.closeStorage();
        }
        {
            LevelStorage storage;
            require(storage.open(directory.string(), "World"), "Could not inspect world storage");
            Tag data;
            require(storage.readLevelDat(data), "Missing level.dat");
            require(data.getInt("SpawnX") == generatedSpawn.x && data.getInt("SpawnY") == generatedSpawn.y
                            && data.getInt("SpawnZ") == generatedSpawn.z,
                    "Generated spawn was not persisted");
            require(data.getInt("Generator", -1) == 1, "A new world does not name its generator");
        }
        {
            Level reopened("World", 4, 67890);
            require(reopened.openStorage(directory.string()), "Could not reopen world");
            require(reopened.getSeed() == 12345, "Saved seed was overwritten");
            require(samePosition(reopened.getSpawnPosition(), generatedSpawn), "Default spawn changed on restart");
            require(reopened.getLoadedChunkCount() == 0, "Restart regenerated chunks to search for spawn");
            reopened.setSpawnPosition(Vector3i(17, 90, -19));
            reopened.closeStorage();
        }
        {
            Level reopened("World", 4, 12345);
            require(reopened.openStorage(directory.string()), "Could not reopen custom-spawn world");
            require(samePosition(reopened.getSpawnPosition(), Vector3i(17, 90, -19)), "Custom spawn changed");
            require(reopened.getLoadedChunkCount() == 0, "Custom spawn caused an unused land search");
            reopened.closeStorage();
        }
        checkDrySpawn(directory, 1, Vector3i(64, 63, 144));
        checkDrySpawn(directory, 11, Vector3i(16, 63, -16));
        checkDimensions(directory, 12345);
        checkDimensions(directory, 67890);
        checkTickingAreas(directory);
        checkPreopenedStorage(directory);
        checkGenerators(directory);
        checkUnknownBlockActors(directory);
        checkEntitySaveBatch(directory);
        checkInterruptedSave(directory);
        checkReadsDuringSave(directory, true);
        checkReadsDuringSave(directory, false);
        checkSaveWithoutJournal(directory);
        checkBlockActorChunks();
        {
            LevelStorage legacy;
            require(legacy.open(directory.string(), "Legacy"), "Could not create legacy world");
            legacy.writeLevelDat("Legacy", 0, Level::UNSET_SPAWN_Y, 0, 0, 1, 12345, 0, 215, false, false, 0,
                           false);
        }
        {
            Level legacy("Legacy", 4, 12345);
            require(legacy.openStorage(directory.string()), "Could not migrate legacy spawn");
            require(legacy.getWorldTick() == 215, "World tick was not restored from level.dat");
            require(samePosition(legacy.getSpawnPosition(), generatedSpawn), "Legacy default spawn changed");
            legacy.closeStorage();
        }
        std::filesystem::remove_all(directory);
        std::cout << "Startup persistence checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Startup persistence checks failed: %s\n", error.what());
        std::filesystem::remove_all(directory);
        return 1;
    }
}

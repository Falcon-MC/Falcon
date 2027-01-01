#include "Core/Json/Json.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/BlockEntityStorage.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/Actor/DataDrivenBlockActor.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// tick() returns at once while the server does not listen: the main thread task step of a tick, where a stored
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

    void writePack(const std::filesystem::path &root, const std::string &name, const std::string &script) {
        writeFile(root / name / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"" + name
                          + "\", \"uuid\": \"00000000-0000-4000-8000-700000000001\", \"version\": [1, 0, 0],"
                            " \"min_engine_version\": [1, 21, 0]},"
                            " \"modules\": [{\"type\": \"script\", \"language\": \"javascript\","
                            " \"uuid\": \"00000000-0000-4000-9000-700000000001\", \"entry\": \"scripts/main.js\","
                            " \"version\": [1, 0, 0]}],"
                            " \"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"beta\"}]}\n");
        writeFile(root / name / "scripts" / "main.js", script);
    }

    const char *const MODULE_UUID = "00000000-0000-4000-9000-700000000001";

    const char *const JAR_BLOCK = R"JSON({
  "format_version": "1.21.90",
  "minecraft:block": {
    "description": { "identifier": "test:jar" },
    "components": { "minecraft:block_entity": { "entity_storage": true } }
  }
})JSON";

    const char *const SCRIPT = R"JS(
import {
    world, system, BlockEntityStorageComponent, BlockEntityStorageInfo, ItemBlockEntityStorageComponent, ItemStack,
} from "@minecraft/server";

const r = {};
const save = () => world.setDynamicProperty("storage", JSON.stringify(r));
const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.message; } };
const dimension = () => world.getDimension("overworld");
const at = (x, z) => dimension().getBlock({ x, y: 100, z });
const where = (x, y, z) => ({ dimension: dimension(), x, y, z });
// made in the event handler, once the world runs
let jarItem;

system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id === "storage:store") {
        const jar = at(1, 1).getComponent("entity_storage");
        r.component = (jar instanceof BlockEntityStorageComponent) + ":" + jar.typeId + ":"
            + BlockEntityStorageComponent.componentId + ":" + jar.size();
        const pig = dimension().spawnEntity("minecraft:pig", { x: 4.5, y: 100, z: 4.5 });
        const id = jar.store(pig);
        r.stored = (id === pig.id) + ":" + jar.size();
        const second = at(3, 3).getComponent("entity_storage");
        r.twice = fail(() => second.store(pig)) + ":" + second.size();
        const infos = jar.getEntities();
        r.infos = infos.length + ":" + (infos[0] instanceof BlockEntityStorageInfo) + ":" + infos[0].definitionId + ":"
            + (infos[0].uniqueId === id);
        r.errors = [fail(() => jar.release("abc")), fail(() => jar.release("12345")),
            fail(() => jar.transfer(id, at(2, 2))), fail(() => jar.transfer(id, at(1, 1))),
            fail(() => jar.store(1)), fail(() => jar.release(7))].join("|");
        r.stoneStorage = String(at(2, 2).getComponent("entity_storage"));
        r.id = id;
        save();
    } else if (event.id === "storage:move") {
        const jar = at(1, 1).getComponent("entity_storage");
        const other = at(3, 3).getComponent("entity_storage");
        r.gone = String(dimension().getEntities({ type: "minecraft:pig" }).length);
        jar.transfer(r.id, at(3, 3));
        r.moved = jar.size() + ":" + other.size();
        const released = other.release(r.id);
        r.released = released.typeId + ":" + (released.id === r.id) + ":" + other.size() + ":"
            + Math.round(released.location.x * 10) / 10 + "," + Math.round(released.location.z * 10) / 10;
        for (let i = 0; i < 4; ++i)
            jar.store(dimension().spawnEntity("minecraft:pig", { x: 5.5, y: 100, z: 5.5 }));
        r.full = fail(() => jar.store(dimension().spawnEntity("minecraft:pig", { x: 6.5, y: 100, z: 6.5 }))) + ":"
            + jar.size();
        r.bookshelf = String(at(7, 7).getComponent("inventory").container.size);
        // a removed entity leaves the storage without coming back into the world
        const pigs = () => dimension().getEntities({ type: "minecraft:pig" }).length;
        const before = pigs();
        r.removed = [jar.totalSize(), other.totalSize(), fail(() => jar.remove("abc")),
            fail(() => jar.remove("12345")), fail(() => jar.remove(jar.getEntities()[0].uniqueId)), jar.size(),
            jar.totalSize(), pigs() - before].join("|");
        save();
    } else if (event.id === "storage:item") {
        jarItem = new ItemStack("test:jar");
        const storage = jarItem.getComponent("block_entity_storage");
        r.itemComponent = [storage instanceof ItemBlockEntityStorageComponent, storage.typeId,
            ItemBlockEntityStorageComponent.componentId, storage.size(), storage.totalSize(),
            String(new ItemStack("minecraft:stone").getComponent("block_entity_storage")),
            jarItem.getComponents().some((c) => c.typeId === "minecraft:block_entity_storage")].join(":");
        const cow = dimension().spawnEntity("minecraft:cow", { x: 8.5, y: 100, z: 8.5 });
        const id = storage.store(cow);
        r.itemStored = [id === cow.id, storage.size(), storage.totalSize(), storage.getEntities()[0].definitionId,
            jarItem.getComponent("block_entity_storage").size()].join(":");
        r.itemErrors = [fail(() => storage.store(cow)), fail(() => storage.release("abc", where(1, 100, 1))),
            fail(() => storage.release(id, where(1, 1000, 1))), fail(() => storage.release(id, where(NaN, 100, 1))),
            fail(() => storage.release(id, where(100, 100, 100))),
            fail(() => storage.release("12345", where(1, 100, 1))),
            fail(() => storage.release(id, { x: 1, y: 100, z: 1 })),
            fail(() => storage.transfer(id, at(2, 2))),
            fail(() => storage.remove("12345"))].join("|") + ":" + storage.size();
        r.itemId = id;
        save();
    } else if (event.id === "storage:item-release") {
        const storage = jarItem.getComponent("block_entity_storage");
        const cows = () => dimension().getEntities({ type: "minecraft:cow" }).length;
        r.itemGone = String(cows());
        const released = storage.release(r.itemId, where(9.25, 100, 9.75));
        r.itemReleased = [released.typeId, released.id === r.itemId, storage.size(),
            [released.location.x, released.location.y, released.location.z].map((v) => Math.round(v * 100) / 100)
                .join(",")].join(":");
        // into the empty jar, then two more on the item for the barrel
        const other = at(3, 3).getComponent("entity_storage");
        const moved = storage.store(dimension().spawnEntity("minecraft:cow", { x: 8.5, y: 100, z: 8.5 }));
        storage.transfer(moved, at(3, 3));
        r.itemTransfer = storage.size() + ":" + other.size() + ":" + (other.getEntities()[0].uniqueId === moved);
        const removed = storage.store(dimension().spawnEntity("minecraft:cow", { x: 8.5, y: 100, z: 8.5 }));
        storage.store(dimension().spawnEntity("minecraft:sheep", { x: 8.5, y: 100, z: 8.5 }));
        storage.remove(removed);
        r.itemRemoved = storage.size() + ":" + storage.getEntities()[0].definitionId;
        at(6, 6).getComponent("inventory").container.setItem(0, jarItem);
        save();
    }
});
)JS";

    std::unique_ptr<json::Value> result(ServerNetworkHandler &owner) {
        const auto it = owner.getWorldDynamicProperties().find("storage");
        require(it != owner.getWorldDynamicProperties().end(), "no result from the storage pack");
        std::unique_ptr<json::Value> parsed = json::parse(it->second.mString);
        require(parsed != nullptr && parsed->isObject(), "the storage pack wrote no JSON");
        return parsed;
    }

    void expect(const json::Value &values, const char *key, const std::string &wanted) {
        const json::Value *value = values.get(key);
        require(value != nullptr, std::string("missing result ") + key);
        const std::string actual = value->mType == json::Value::Type::Boolean ? (value->mBoolean ? "true" : "false")
                                                                              : value->string();
        require(actual == wanted, std::string(key) + ": expected \"" + wanted + "\", got \"" + actual + "\"");
    }

    // without upcoming_creator_features the game rejects a block storing entities
    void checkStorageNeedsExperiment(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "gated";
        writePack(packs, "gated", "");
        writeFile(packs / "gated" / "blocks" / "jar.json", JAR_BLOCK);
        ServerNetworkHandler probe("Script block storage gate", "", 1);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry &registry = CustomContentRegistry::getInstance();
        registry.reset();
        registry.setUpcomingCreatorFeatures(false);
        registry.load(manager, probe.getItemDefinitions(), probe.getBlockDefinitions());
        require(registry.findBlock("test:jar") == nullptr, "an entity_storage block loaded without the experiment");
        registry.reset();
        registry.setUpcomingCreatorFeatures(true);
        registry.load(manager, probe.getItemDefinitions(), probe.getBlockDefinitions());
        const CustomBlockDefinition *jar = registry.findBlock("test:jar");
        require(jar != nullptr && jar->mEntityStorage, "entity_storage was not read");
        registry.reset();
    }

    const char *const CRATE = R"({"dynamic_properties": true, "container": {"slot_count": 5, "title": "Crate"}})";

    std::string blockFile(const std::string &identifier, const std::string &blockEntity,
                          const std::string &extra = std::string(), const std::string &format = "1.26.20") {
        return "{\"format_version\": \"" + format + "\", \"minecraft:block\": {\"description\": {\"identifier\": \""
               + identifier + "\"}, \"components\": {\"minecraft:block_entity\": " + blockEntity + extra + "}}}";
    }

    // a container needs the experiment before format 1.26.20, a slot_count from 1 to 54 and no crafting table
    void checkContainerDefinitions(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "containers";
        writePack(packs, "containers", "");
        const std::filesystem::path blocks = packs / "containers" / "blocks";
        writeFile(blocks / "crate.json",
                  blockFile("test:crate", CRATE));
        writeFile(blocks / "empty.json", blockFile("test:empty", R"({"container": {"slot_count": 0}})"));
        writeFile(blocks / "huge.json", blockFile("test:huge", R"({"container": {"slot_count": 55}})"));
        writeFile(blocks / "bench.json", blockFile("test:bench", R"({"container": {"slot_count": 9}})",
                                                   R"(, "minecraft:crafting_table": {"crafting_tags": ["x"]})"));
        writeFile(blocks / "plain.json", blockFile("test:plain", "{}"));
        writeFile(blocks / "old.json", blockFile("test:old_crate", CRATE, std::string(), "1.26.10"));
        ServerNetworkHandler probe("Script block containers", "", 1);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry &registry = CustomContentRegistry::getInstance();
        registry.reset();
        registry.setUpcomingCreatorFeatures(false);
        registry.load(manager, probe.getItemDefinitions(), probe.getBlockDefinitions());
        require(registry.findBlock("test:crate") != nullptr, "a 1.26.20 container block needed the experiment");
        require(registry.findBlock("test:old_crate") == nullptr,
                "a container block older than 1.26.20 loaded without the experiment");
        const CustomBlockDefinition *plain = registry.findBlock("test:plain");
        require(plain != nullptr && plain->mBlockEntity && !plain->mDynamicProperties && plain->mContainerSlots == 0,
                "a bare block_entity was not read");
        registry.reset();
        registry.setUpcomingCreatorFeatures(true);
        registry.load(manager, probe.getItemDefinitions(), probe.getBlockDefinitions());
        const CustomBlockDefinition *crate = registry.findBlock("test:crate");
        require(crate != nullptr && crate->mBlockEntity && crate->mDynamicProperties && crate->mContainerSlots == 5
                        && crate->mContainerTitle.has_value() && *crate->mContainerTitle == "Crate",
                "the crate's container was not read");
        require(registry.findBlock("test:empty") == nullptr && registry.findBlock("test:huge") == nullptr,
                "a slot_count outside 1 to 54 was accepted");
        require(registry.findBlock("test:bench") == nullptr, "a container loaded next to a crafting table");
        registry.reset();
    }

    // placed, the crate gets its actor; saved and loaded, the slots and title stay; broken, its items drop
    void checkContainerActor(ServerNetworkHandler &owner, Level &level) {
        const Vector3i at(5, 100, 5);
        level.setBlock(at, BlockState("test:crate"), false);
        DataDrivenBlockActor *crate = level.getBlockActors().find<DataDrivenBlockActor>(at);
        require(crate != nullptr && crate->getContainer() != nullptr
                        && crate->getContainer()->getContainerSize() == 5,
                "the placed crate has no five slot container");
        ItemStack apple;
        apple.mDefinition = std::make_shared<ItemDefinition>("minecraft:apple", 1, false, Tag());
        apple.mCount = 3;
        crate->getContainer()->setContainerItem(4, apple);

        const Tag saved = crate->saveWithPosition();
        require(saved.getString("id") == "DataDriven" && saved.getByte("slot_count") == 5
                        && saved.getString("title") == "Crate",
                "the crate did not save its slots and title");
        const Tag spawn = crate->getSpawnCompound();
        require(spawn.getByte("slot_count") == 5 && spawn.getString("title") == "Crate" && !spawn.contains("Items"),
                "the client does not get the crate's slots and title alone");

        DataDrivenBlockActor loaded;
        loaded.loadNbt(saved, owner.getCodecContext());
        require(loaded.getContainer() != nullptr && loaded.getContainer()->getContainerSize() == 5
                        && loaded.getContainer()->getContainerItem(4).mCount == 3,
                "the crate's item did not load");
        CustomBlockDefinition smaller = *CustomContentRegistry::getInstance().findBlock("test:crate");
        smaller.mContainerSlots = 3;
        loaded.configure(smaller);
        require(loaded.getContainer()->getContainerSize() == 3, "a smaller definition kept the old slots");

        BlockActionHandler::destroyBlock(owner, level, at, BlockState("test:crate"), true, ItemStack::air());
        require(level.getBlockActors().find(at) == nullptr, "the broken crate kept its block actor");

        level.setBlock(at, BlockState("test:crate"), false);
        crate = level.getBlockActors().find<DataDrivenBlockActor>(at);
        require(crate != nullptr && crate->getContainer() != nullptr, "the crate was not recreated");
        crate->getContainer()->setContainerItem(4, apple);
        crate->enableEntityStorage();
        Tag states = Tag::ofCompound();
        states.putInt("test:variant", 1);
        level.setBlock(at, BlockState("test:crate", states), false);
        require(level.getBlockActors().find(at) == crate && crate->getContainer()->getContainerItem(4).mCount == 3,
                "a state change discarded the same block's actor");

        level.setBlock(at, BlockState("test:other_crate"), false);
        auto *replacement = level.getBlockActors().find<DataDrivenBlockActor>(at);
        require(replacement != nullptr && replacement->getContainer() != nullptr
                        && replacement->getContainer()->getContainerItem(4).isAir()
                        && replacement->getEntityStorage() == nullptr
                        && replacement->getTitle() == "Other crate",
                "the replacement block inherited the old crate's data");
    }

    // the saved tag round-trips: buckets by module, the entity save with UniqueID and Definition
    void checkStorageRecord() {
        BlockEntityStorage storage;
        Tag pig = Tag::ofCompound();
        pig.putLong("UniqueID", 42);
        pig.putString("Definition", "minecraft:pig");
        storage.add("module", pig);
        Tag data = Tag::ofCompound();
        storage.save(data);
        const Tag *buckets = data.get("BlockEntityStorage");
        require(buckets != nullptr && buckets->isList() && buckets->getList().size() == 1
                        && buckets->getList()[0].getString("Bucket") == "module",
                "the storage did not save one bucket");
        BlockEntityStorage restored;
        restored.load(data);
        require(restored.contains(42) && restored.total() == 1, "the storage did not load its entity");
        Tag taken;
        require(restored.take("module", 42, taken) && taken.getString("Definition") == "minecraft:pig",
                "the stored entity did not come out");
        Tag empty = data;
        restored.save(empty);
        require(!empty.contains("BlockEntityStorage"), "an empty storage kept its tag");
    }

    void run(const std::filesystem::path &directory) {
        checkStorageRecord();
        checkStorageNeedsExperiment(directory);
        checkContainerDefinitions(directory);

        const std::filesystem::path packs = directory / "packs";
        writePack(packs, "storage", SCRIPT);
        writeFile(packs / "storage" / "blocks" / "jar.json", JAR_BLOCK);
        writeFile(packs / "storage" / "blocks" / "crate.json",
                  blockFile("test:crate", CRATE));
        writeFile(packs / "storage" / "blocks" / "other_crate.json",
                  blockFile("test:other_crate", R"({"container": {"slot_count": 5, "title": "Other crate"}})"));
        CustomContentRegistry::getInstance().setUpcomingCreatorFeatures(true);

        ServerNetworkHandler owner("Script block storage", "", 1);
        ScriptEngine &engine = owner.getScriptEngine();
        engine.bindHost(owner);
        // a script spawns only what has a definition
        EntityDefinitions::initialize();
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry::getInstance().load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        require(engine.loadPacks(manager.getPacks()) == 1, "the storage pack did not start");
        engine.startup();

        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        level.setBlock(Vector3i(7, 100, 7), BlockState("minecraft:chiseled_bookshelf"), false);
        level.getBlockActors().getOrCreate<ChiseledBookshelfBlockActor>(Vector3i(7, 100, 7));
        level.setBlock(Vector3i(1, 100, 1), BlockState("test:jar"), false);
        level.setBlock(Vector3i(2, 100, 2), BlockState("minecraft:stone"), false);
        level.setBlock(Vector3i(3, 100, 3), BlockState("test:jar"), false);
        engine.tick(0);

        engine.emitScriptEvent("storage:store", "");
        ServerTickProbe::runMainThreadTasks(owner);

        BlockActor *jar = level.getBlockActors().find(Vector3i(1, 100, 1));
        require(jar != nullptr && std::string(jar->getBlockActorId()) == "DataDriven",
                "the jar has no data-driven block actor");
        const Tag saved = jar->saveWithPosition();
        const Tag *buckets = saved.get("BlockEntityStorage");
        require(buckets != nullptr && buckets->isList() && buckets->getList().size() == 1, "the jar saved no bucket");
        const Tag &bucket = buckets->getList()[0];
        const Tag *entities = bucket.get("Entities");
        require(bucket.getString("Bucket") == MODULE_UUID && entities != nullptr && entities->isList()
                        && entities->getList().size() == 1
                        && entities->getList()[0].getString("Definition") == "minecraft:pig",
                "the bucket is not keyed by the module or lost the pig");

        engine.emitScriptEvent("storage:move", "");
        ServerTickProbe::runMainThreadTasks(owner);

        level.setBlock(Vector3i(6, 100, 6), BlockState("minecraft:barrel"), false);
        level.getBlockActors().getOrCreate<BarrelBlockActor>(Vector3i(6, 100, 6));
        engine.emitScriptEvent("storage:item", "");
        ServerTickProbe::runMainThreadTasks(owner);
        engine.emitScriptEvent("storage:item-release", "");
        ServerTickProbe::runMainThreadTasks(owner);

        // the item keeps its entities in the block's format, at the top of its tag
        BlockActor *barrel = level.getBlockActors().find(Vector3i(6, 100, 6));
        require(barrel != nullptr && barrel->getContainer() != nullptr, "the barrel has no container");
        const ItemStack &carried = barrel->getContainer()->getContainerItem(0);
        BlockEntityStorage onItem;
        onItem.load(carried.mTag);
        const std::vector<Tag> *itemBucket = onItem.bucket(MODULE_UUID);
        require(itemBucket != nullptr && itemBucket->size() == 1 && onItem.total() == 1
                        && (*itemBucket)[0].getString("Definition") == "minecraft:sheep",
                "the item did not keep its sheep in the module's bucket");

        const std::unique_ptr<json::Value> r = result(owner);
        expect(*r, "component", "true:minecraft:entity_storage:minecraft:entity_storage:0");
        expect(*r, "stored", "true:1");
        expect(*r, "twice", "Error:The entity is already stored.:0");
        expect(*r, "gone", "0");
        expect(*r, "infos", "1:true:minecraft:pig:true");
        expect(*r, "errors",
               "Error:Invalid entity ID.|Error:The entity was not found in storage.|"
               "Error:The target block does not have entity storage.|"
               "Error:The target block is the same entity storage.|TypeError:Native type conversion failed.\nFunction argument [0] ('entity') in function 'BlockEntityStorageComponent::store' expected type: Entity.|"
               "TypeError:Native type conversion failed.\nFunction argument [0] ('entityId') in function 'BlockEntityStorageComponent::release' expected type: string.");
        expect(*r, "stoneStorage", "undefined");
        expect(*r, "moved", "0:1");
        expect(*r, "released", "minecraft:pig:true:0:4.5,4.5");
        expect(*r, "full", "Error:Entity storage is full.:4");
        expect(*r, "bookshelf", "6");
        expect(*r, "removed",
               "4|0|Error:Invalid entity ID.|Error:The entity was not found in storage.|ok|3|3|0");
        expect(*r, "itemComponent",
               "true:minecraft:block_entity_storage:minecraft:block_entity_storage:0:0:undefined:true");
        expect(*r, "itemStored", "true:1:1:minecraft:cow:1");
        expect(*r, "itemErrors",
               "Error:The entity is already stored.|Error:Invalid entity ID.|LocationOutOfWorldBoundariesError:"
               "Trying to access location (1.0, 1000.0, 1.0) which is outside of the world boundaries.|TypeError:NaN "
               "value is not supported.\nInterface property ['x'] in interface 'DimensionLocation' expected type: "
               "number.\nFailed parsing interface to Function argument [1] ('location') in function '"
               "ItemBlockEntityStorageComponent::release' expected type: DimensionLocation.|LocationInUnloadedChunkError:"
               "Trying to access location (100.0, 100.0, 100.0) which is not in a chunk currently loaded and ticking.|"
               "Error:The entity was not found in storage.|TypeError:Native setter cannot be assigned null or "
               "undefined.\nInterface property ['dimension'] in interface 'DimensionLocation' expected type: "
               "Dimension.\nFailed parsing interface to Function argument [1] ('location') in function '"
               "ItemBlockEntityStorageComponent::release' expected type: DimensionLocation.|"
               "Error:The target block does not have entity storage.|Error:The entity was not found in storage.:1");
        expect(*r, "itemGone", "0");
        expect(*r, "itemReleased", "minecraft:cow:true:0:9.25,100,9.75");
        expect(*r, "itemTransfer", "0:1:true");
        expect(*r, "itemRemoved", "1:minecraft:sheep");

        // a pack block has no class: its block actor leaves once the block is replaced
        level.setBlock(Vector3i(3, 100, 3), BlockState("minecraft:stone"), false);
        // owner.tick returns at once while the server does not listen: the block actor step of a tick
        level.getBlockActors().tick(owner);
        require(level.getBlockActors().find(Vector3i(3, 100, 3)) == nullptr, "the replaced jar kept its block actor");

        checkContainerActor(owner, level);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-block-storage-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Script block storage regression failed: " << error.what() << '\n';
        result = 1;
    }
    CustomContentRegistry::getInstance().reset();
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

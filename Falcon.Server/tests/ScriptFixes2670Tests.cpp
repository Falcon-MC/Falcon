#include "Core/Json/Json.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Actor/HopperBlockActor.h"
#include "World/Level/Block/Inventory/SimpleContainerInventory.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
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

    void writePack(const std::filesystem::path &root, const std::string &name, const std::string &script) {
        writeFile(root / name / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"" + name
                          + "\", \"uuid\": \"00000000-0000-4000-8000-600000002670\", \"version\": [1, 0, 0],"
                            " \"min_engine_version\": [1, 21, 0]},"
                            " \"modules\": [{\"type\": \"script\", \"language\": \"javascript\","
                            " \"uuid\": \"00000000-0000-4000-9000-600000002670\", \"entry\": \"scripts/main.js\","
                            " \"version\": [1, 0, 0]}],"
                            " \"dependencies\": [{\"module_name\": \"@minecraft/server\","
                            " \"version\": \"2.11.0\"}]}\n");
        writeFile(root / name / "scripts" / "main.js", script);
    }

    // from format 1.26.20 a container needs no experiment; before it the document still fails without one
    const char *const CRATE_BLOCK = R"JSON({
  "format_version": "1.26.20",
  "minecraft:block": {
    "description": { "identifier": "test:crate" },
    "components": { "minecraft:block_entity": { "container": { "slot_count": 9 } } }
  }
})JSON";

    const char *const OLD_CRATE_BLOCK = R"JSON({
  "format_version": "1.26.10",
  "minecraft:block": {
    "description": { "identifier": "test:old_crate" },
    "components": { "minecraft:block_entity": { "container": { "slot_count": 9 } } }
  }
})JSON";

    const char *const SCRIPT = R"JS(
import { world, system, ItemStack } from "@minecraft/server";

const r = {};
const save = () => world.setDynamicProperty("fixes", JSON.stringify(r));
const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.message; } };

let refusePickup = true;
world.beforeEvents.entityItemPickup.subscribe((e) => {
    if (e.entity.typeId === "minecraft:hopper_minecart" && refusePickup) {
        e.cancel = true;
        refusePickup = false;
    }
});
world.afterEvents.entityItemPickup.subscribe((e) => {
    r.pickups = (r.pickups || "") + e.entity.typeId + ":"
        + e.items.map((item) => item.typeId + "x" + item.amount).join(",") + ";";
    save();
});

system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "fixes:run")
        return;
    const dimension = world.getDimension("overworld");
    const player = world.getPlayers().find((p) => p.name === "Alex");

    const original = player.nameTag;
    player.nameTag = "Nametag";
    const changed = player.nameTag;
    player.nameTag = "";
    r.nameTag = [original, changed, player.nameTag, player.name].join("|");

    player.onScreenDisplay.setActionBar(["Kills: ", { text: "1" }]);
    world.setDynamicProperty("nul", "a\0b");
    const tagged = new ItemStack("apple");
    tagged.nameTag = "x\0y\0z";
    r.nul = world.getDynamicProperty("nul").length + ":" + tagged.nameTag.length;

    const container = player.getComponent("inventory").container;
    const pearls = new ItemStack("ender_pearl", 1);
    pearls.amount = 40;
    container.setItem(0, pearls);
    const swords = new ItemStack("diamond_sword", 1);
    swords.amount = 3;
    container.getSlot(1).setItem(swords);
    r.clamp = pearls.amount + ":" + container.getItem(0).amount + ":" + container.getItem(1).amount;

    const origin = { x: 0.5, y: 101, z: 0.5 };
    const down = { x: 0, y: -1, z: 0 };
    r.ray = [fail(() => dimension.getBlockFromRay(origin, down, { maxDistance: 3e9 })),
        fail(() => dimension.getBlockBelow({ x: 0, y: 101, z: 0 }, { maxDistance: -2147483649 })),
        fail(() => dimension.getEntitiesFromRay(origin, down, { maxDistance: Infinity })),
        dimension.getBlockFromRay(origin, down, { maxDistance: 2147483647 }).block.typeId].join("|");

    const color = dimension.getBlock({ x: 3, y: 120, z: 3 }).getComponent("minecraft:map_color");
    r.mapColor = (color !== undefined) + ":" + color.tintMethod + ":" + color.color.alpha;

    const crate = dimension.getBlock({ x: 2, y: 100, z: 2 });
    const inventory = crate.getComponent("minecraft:inventory");
    r.crate = crate.typeId + ":" + (inventory !== undefined) + ":" + inventory.container.size;
    save();
});
)JS";

    std::unique_ptr<json::Value> result(ServerNetworkHandler &owner) {
        const auto it = owner.getWorldDynamicProperties().find("fixes");
        require(it != owner.getWorldDynamicProperties().end(), "no result from the fixes pack");
        std::unique_ptr<json::Value> parsed = json::parse(it->second.mString);
        require(parsed != nullptr && parsed->isObject(), "the fixes pack wrote no JSON");
        return parsed;
    }

    void expect(const json::Value &values, const char *key, const std::string &wanted) {
        const json::Value *value = values.get(key);
        require(value != nullptr, std::string("missing result ") + key);
        const std::string actual = value->string();
        require(actual == wanted, std::string(key) + ": expected \"" + wanted + "\", got \"" + actual + "\"");
    }

    ServerPlayer &addPlayer(ServerNetworkHandler &owner, Level &level, const char *name, const Vector3f &position) {
        static unsigned long long serial = 7000;
        ++serial;
        const NetworkIdentifier id(std::to_string(serial), serial);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, serial, &owner).first->second;
        player.setName(name);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(position);
        return player;
    }

    ItemActor *dropDiamonds(ServerNetworkHandler &owner, Level &level, int32_t count) {
        ItemActor *item = ItemActorHandler::dropItem(owner, level, Vector3f(5.5f, 100.2f, 5.5f),
                                                     owner.createItemStack("minecraft:diamond", count),
                                                     Vector3f(0.0f, 0.0f, 0.0f), 0);
        require(item != nullptr, "no fixture item entity");
        return item;
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "packs";
        writePack(packs, "fixes", SCRIPT);
        writeFile(packs / "fixes" / "blocks" / "crate.json", CRATE_BLOCK);
        writeFile(packs / "fixes" / "blocks" / "old_crate.json", OLD_CRATE_BLOCK);

        ServerNetworkHandler owner("Script fixes 26.70", "", 2);
        ScriptEngine &engine = owner.getScriptEngine();
        engine.bindHost(owner);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry &registry = CustomContentRegistry::getInstance();
        registry.load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        require(registry.findBlock("test:crate") != nullptr, "a 1.26.20 container block needed the experiment");
        require(registry.findBlock("test:old_crate") == nullptr, "a 1.26.10 container block loaded without it");
        require(engine.loadPacks(manager.getPacks()) == 1, "the fixes pack did not start");
        engine.startup();

        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        level.setBlock(Vector3i(0, 100, 0), BlockState("minecraft:stone"), false);
        level.setBlock(Vector3i(2, 100, 2), BlockState("test:crate"), false);
        ServerPlayer &alex = addPlayer(owner, level, "Alex", Vector3f(8.5f, 100.0f, 8.5f));
        ServerPlayer &viewer = addPlayer(owner, level, "Steve", Vector3f(9.5f, 100.0f, 8.5f));
        engine.tick(0);
        std::vector<std::string> nameTags;
        std::string actionBar;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            if (id == viewer.getNetworkIdentifier() && type == SetActorDataPacket::ID) {
                ReadOnlyBinaryStream body(bytes);
                SetActorDataPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                if (packet.mRuntimeActorId == (int64_t) alex.getRuntimeId()) {
                    for (const EntityDataEntry &entry: packet.mMetadata.mEntries) {
                        if (entry.mId == 4 && entry.mFormat == EntityDataFormat::String)
                            nameTags.push_back(entry.mStringValue);
                    }
                }
            }
            if (id == alex.getNetworkIdentifier() && type == SetTitlePacket::ID) {
                ReadOnlyBinaryStream body(bytes);
                SetTitlePacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                if (packet.mType == SetTitlePacket::Type::ActionbarJson)
                    actionBar = packet.mText;
            }
            return false;
        });
        engine.emitScriptEvent("fixes:run", "");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        expect(*result(owner), "nameTag", "Alex|Nametag||Alex");
        require(nameTags == std::vector<std::string>{"Nametag", ""}, "the viewer missed a player name tag update");
        require(actionBar == R"({"rawtext":[{"text":"Kills: "},{"text":"1"}]})", "wrong action bar: " + actionBar);

        // a hopper minecart reports what it took: part of a stack, nothing once full, then a whole stack
        ServerActor *cart = owner.spawnActor(level, "minecraft:hopper_minecart", Vector3f(5.5f, 100.0f, 5.5f));
        require(cart != nullptr, "no fixture hopper minecart");
        SimpleContainerInventory hopper(1);
        hopper.setContainerItem(0, owner.createItemStack("minecraft:diamond", 60));
        ItemActor *diamonds = dropDiamonds(owner, level, 10);
        require(!HopperBlockActor::pickUpItems(owner, level, 5.0f, 99.5f, 5.0f, 6.0f, 101.0f, 6.0f, hopper, cart)
                        && diamonds->getItem().mCount == 10 && hopper.getContainerItem(0).mCount == 60,
                "a cancelled minecart pickup changed the container or drop");
        require(HopperBlockActor::pickUpItems(owner, level, 5.0f, 99.5f, 5.0f, 6.0f, 101.0f, 6.0f, hopper, cart),
                "the minecart took none of a stack it had room for");
        require(diamonds->getItem().mCount == 6, "the minecart took more than it had room for");
        require(!HopperBlockActor::pickUpItems(owner, level, 5.0f, 99.5f, 5.0f, 6.0f, 101.0f, 6.0f, hopper, cart),
                "a full minecart took an item");
        hopper.setContainerItem(0, ItemStack());
        require(HopperBlockActor::pickUpItems(owner, level, 5.0f, 99.5f, 5.0f, 6.0f, 101.0f, 6.0f, hopper, cart),
                "the minecart left the rest of the stack");

        const std::unique_ptr<json::Value> r = result(owner);
        expect(*r, "nul", "3:5");
        // an item stack's amount is clamped to its maximum when it is set, and a slot keeps that amount
        expect(*r, "clamp", "16:16:1");
        const std::string bounds = ", Property bounds: [-2147483648, 2147483647]";
        expect(*r, "ray",
               "PropertyOutOfBoundsError:Unsupported or out of bounds value set on Property: maxDistance"
                       + bounds
                       + "|ArgumentOutOfBoundsError:Unsupported or out of bounds value passed to function argument [0]. "
                         "Value: -2147483649.00, Argument bounds: [-2147483648, 2147483647]|TypeError:Infinity value is "
                         "not supported.\nInterface property ['maxDistance'] in interface 'EntityRaycastOptions' expected "
                         "type: number | undefined.\nFailed parsing interface to Function argument [2] ('options') in "
                         "function 'Dimension::getEntitiesFromRay' expected type: EntityRaycastOptions | undefined."
                         "|minecraft:stone");
        expect(*r, "mapColor", "true:None:0");
        expect(*r, "crate", "test:crate:true:9");
        expect(*r, "pickups",
               "minecraft:hopper_minecart:minecraft:diamondx4;minecraft:hopper_minecart:minecraft:diamondx6;");
        engine.shutdown();
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-fixes-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Script fixes 26.70 regression failed: " << error.what() << '\n';
        result = 1;
    }
    CustomContentRegistry::getInstance().reset();
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

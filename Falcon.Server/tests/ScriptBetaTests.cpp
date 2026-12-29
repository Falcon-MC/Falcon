#include "Core/Event/EventBus.h"
#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/ScriptMessagePacket.h"
#include "Protocol/Packets/ServerboundPackSettingChangePacket.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/Commands/PlayerCommandOrigin.h"
#include "Server/Commands/TellCommand.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/GameRules.h"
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
                  "{\"format_version\": 3, \"header\": {\"name\": \"" + name
                          + "\", \"description\": \"pack event tests\","
                            " \"uuid\": \"00000000-0000-4000-8000-400000000001\", \"version\": \"1.0.0\","
                            " \"min_engine_version\": \"1.26.70\"},"
                            " \"modules\": [{\"type\": \"script\", \"language\": \"javascript\","
                            " \"uuid\": \"00000000-0000-4000-9000-400000000001\", \"entry\": \"scripts/main.js\","
                            " \"version\": \"1.0.0\"}],"
                            " \"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"beta\"}],"
                            " \"metadata\": {\"authors\": [\"Falcon\"]},"
                            " \"settings\": [{\"type\": \"toggle\", \"name\": \"test:enabled\", \"text\": \"Enabled\","
                            " \"default\": false},"
                            " {\"type\": \"slider\", \"name\": \"test:speed\", \"text\": \"Speed\","
                            " \"default\": 2, \"min\": 1, \"max\": 4, \"step\": 0.5},"
                            " {\"type\": \"dropdown\", \"name\": \"test:mode\", \"text\": \"Mode\", \"default\": \"a\","
                            " \"options\": [{\"name\": \"a\", \"text\": \"A\"}, {\"name\": \"b\", \"text\": \"B\"}]},"
                            " {\"type\": \"multiselect\", \"name\": \"test:choices\", \"text\": \"Choices\","
                            " \"default\": [\"a\"],"
                            " \"options\": [{\"name\": \"a\", \"text\": \"A\"}, {\"name\": \"b\", \"text\": \"B\"}]}]}\n");
        writeFile(root / name / "scripts" / "main.js", script);
    }

    const char *const BETA = R"JS(
import { world, system, BlockBoundingBoxUtils, BlockVolume, ItemStack, ListBlockVolume, PoiBlockOccupancyFilter,
    WatchdogTerminateReason, MessageReceiveAfterEvent, PackSettingChangeAfterEvent } from "@minecraft/server";

const r = {};
const log = (line) => { r.events = (r.events || "") + line + ";"; };
const save = () => world.setDynamicProperty("beta", JSON.stringify(r));

const messages = [];
const settings = [];
r.initialSettings = JSON.stringify(world.getPackSettings());
world.afterEvents.messageReceive.subscribe((e) => {
    messages.push([e.id, e.message, e.player.name, e instanceof MessageReceiveAfterEvent]);
    r.messages = JSON.stringify(messages);
    save();
});
world.afterEvents.packSettingChange.subscribe((e) => {
    settings.push([e.settingName, e.settingValue, world.getPackSettings()[e.settingName],
        e instanceof PackSettingChangeAfterEvent]);
    r.settingChanges = JSON.stringify(settings);
    save();
});

world.beforeEvents.playerPlaceBlock.subscribe((e) => {
    log("place:" + e.permutationToPlace.type.id + ":" + e.face + ":" + e.faceLocation.x + ":" + e.block.x + ","
        + e.block.y + "," + e.block.z + ":" + e.player.name + ":" + e.dimension.id);
    e.cancel = e.permutationToPlace.type.id === "minecraft:dirt";
});
// the 26.70 beta dropped the item attack before event
r.itemAttack = String(world.beforeEvents.playerItemAttackEntity);
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "beta:shulker")
        return;
    const box = new ItemStack("red_shulker_box");
    const inventory = box.getComponent("inventory");
    inventory.container.setItem(3, new ItemStack("diamond", 5));
    r.shulker = [inventory.container.size, inventory.container.getItem(3).amount,
        box.clone().getComponent("inventory").container.getItem(3).typeId,
        new ItemStack("chest").getComponent("inventory") === undefined].join("|");
    save();
});
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "beta:sound")
        return;
    const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.message; } };
    const overworld = world.getDimension("overworld");
    const player = world.getPlayers()[0];
    const attached = overworld.playSound("random.orb", player);
    const fixed = overworld.playSound("random.orb", { x: 0, y: 100, z: 0 });
    r.sound = [attached.attachedEntity === player, fixed.attachedEntity === undefined,
        fail(() => overworld.playSound("random.orb", player, { isBroadcast: true }))].join("|");
    save();
});
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "beta:music")
        return;
    const player = world.getPlayers()[0];
    const everyone = world.playMusic("record.cat");
    const mine = player.playMusic("record.cat", { loop: true });
    r.music = [everyone.constructor.name, everyone.soundEventId, String(everyone.recipient), mine.recipient === player,
        String(player.playMusic("record.cat", { fade: 2 })), String(world.queueMusic("record.cat"))].join("|");
    save();
});
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "beta:namespaces")
        return;
    const overworld = world.getDimension("overworld");
    const player = world.getPlayers()[0];
    const volume = new BlockVolume({ x: 0, y: 99, z: 0 }, { x: 0, y: 99, z: 0 });
    r.namespaces = [player.matches({ namespaces: ["minecraft"] }), player.matches({ namespaces: ["test"] }),
        player.matches({ excludeNamespaces: ["minecraft"] }), player.matches({ namespaces: [] }),
        overworld.containsBlock(volume, { includeNamespaces: ["minecraft"] }),
        overworld.containsBlock(volume, { excludeNamespaces: ["minecraft"] }),
        overworld.containsBiomes(volume, { includeNamespaces: ["minecraft"] }, false),
        overworld.containsBiomes(volume, { excludeNamespaces: ["minecraft"] }, false)].join("|");
    const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.message; } };
    // the top of the stone is 1.5 below: the legacy ray drops 1.9 to 1, the precise one keeps it
    const origin = { x: 0.5, y: 101.5, z: 0.5 };
    const down = { x: 0, y: -1, z: 0 };
    const hit = (options) => String(overworld.getBlockFromRay(origin, down, options)?.block.typeId);
    r.precise = [hit({ maxDistance: 1.9 }), hit({ maxDistance: 1.9, usePreciseRaycast: true }),
        fail(() => overworld.getEntitiesFromRay(origin, down, { maxDistance: -1, usePreciseRaycast: true })),
        overworld.getEntitiesFromRay(origin, down, { maxDistance: -1 }).length,
        String(overworld.getBlockBelow({ x: 0, y: 102, z: 0 }, { maxDistance: 1.9999, usePreciseRaycast: true }))]
        .join("|");
    save();
});
const note = (key, line) => { r[key] = (r[key] || "") + line + ";"; save(); };
world.afterEvents.portalActivate.subscribe((e) => {
    note("portal", e.dimension.id + ":" + e.location.x + "," + e.location.y + "," + e.location.z + ":"
        + (e.player === undefined ? "none" : e.player.name));
});
world.afterEvents.playerDimensionChange.subscribe((e) => {
    note("travel", e.player.name + ":" + e.toDimension.id + ":" + e.source);
    if (e.source === "PlayerRespawn")
        note("respawnTravel", [e.toLocation.x, e.toLocation.y, e.toLocation.z].join(","));
});
world.afterEvents.playerSpawn.subscribe((e) => {
    if (!e.initialSpawn) {
        const { x, y, z } = e.player.location;
        note("respawnLocation", [x, y, z].join(","));
    }
});
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id !== "beta:tryTeleport")
        return;
    const player = world.getPlayers().find((entry) => entry.name === "Alex");
    const moved = player.tryTeleport({ x: 2.5, y: 80, z: 2.5 }, {
        dimension: world.getDimension("nether"), checkForBlocks: true, rotation: { x: 10, y: 20 },
    });
    const { x, y } = player.getRotation();
    note("tryTeleport", [moved, x, y].join(":"));
});
system.beforeEvents.startup.subscribe((event) => {
    event.itemComponentRegistry.registerCustomComponent("test:release", {
        onReleaseUse(e) {
            note("release", e.itemStack.typeId + ":" + e.remainingUseDuration + ":" + e.source.name);
        },
    });
});
world.afterEvents.playerUseNameTag.subscribe((e) => {
    log("named:" + e.entityNamed.typeId + ":" + e.newName + ":" + String(e.previousName) + ":" + e.player.name);
});
world.beforeEvents.chatSend.subscribe((e) => {
    log("beforeChat:" + e.message + ":" + (e.targets === undefined ? "all" : e.targets.map((p) => p.name).join(",")));
    e.cancel = e.message === "stop";
});
world.afterEvents.chatSend.subscribe((e) => {
    log("chat:" + e.message + ":" + (e.targets === undefined ? "all" : e.targets.map((p) => p.name).join(",")));
});

system.afterEvents.scriptEventReceive.subscribe((event) => {
    const overworld = world.getDimension("overworld");
    if (event.id === "beta:weather") {
        r.weather = (r.weather === undefined ? "" : r.weather + ",") + overworld.getWeather();
        r.netherWeather = world.getDimension("nether").getWeather();
    } else if (event.id === "beta:thunder") {
        overworld.setWeather("Thunder");
    } else if (event.id === "beta:boxes") {
        const U = BlockBoundingBoxUtils;
        const v = (p) => p.x + "," + p.y + "," + p.z;
        const b = (box) => box === undefined ? "undefined" : v(box.min) + ">" + v(box.max);
        const box = U.createValid({ x: 3.9, y: -1.5, z: 0 }, { x: -2.2, y: 4, z: 1 });
        const other = { min: { x: 1, y: 1, z: 1 }, max: { x: 6, y: 6, z: 6 } };
        r.boxes = [b(box), b(U.dilate(box, { x: 1, y: 1.9, z: -3 })), U.equals(box, box), U.equals(box, other),
            b(U.expand(box, other)), v(U.getCenter(other)), b(U.getIntersection(box, other)),
            b(U.getIntersection(box, { min: { x: 9, y: 9, z: 9 }, max: { x: 10, y: 10, z: 10 } })),
            v(U.getSpan(box)), U.intersects(box, other), U.isInside(box, { x: -1.9, y: 4.9, z: 1 }),
            U.isInside(box, { x: 4, y: 0, z: 0 }), U.isValid(box),
            U.isValid({ min: { x: 1, y: 0, z: 0 }, max: { x: 0, y: 0, z: 0 } }),
            b(U.translate(box, { x: 1.5, y: -2.5, z: 0 }))].join("|");
        r.volumeBox = b(new BlockVolume({ x: 2, y: 5, z: 1 }, { x: -1, y: 3, z: 4 }).getBoundingBox());
        try {
            new ListBlockVolume([]).getBoundingBox();
            r.emptyBox = "ok";
        } catch (e) {
            r.emptyBox = e.name + ":" + e.message;
        }
        r.boxCtor = (() => { try { new U(); return "ok"; } catch (e) { return e.name; } })();
        r.enums = PoiBlockOccupancyFilter.Any + ":" + WatchdogTerminateReason.Hang;
        const structures = (p) => { try { return JSON.stringify(overworld.getGeneratedStructures(p)); } catch (e) { return e.name; } };
        r.structures = [structures({ x: 2.5, y: 70, z: 3 }), structures({ x: 2, y: 65, z: 3 }),
            structures({ x: 2, y: 400, z: 3 }), structures({ x: 5000, y: 70, z: 5000 })].join("|");
        const stoneBlock = overworld.getBlock({ x: 1, y: 99, z: 1 });
        stoneBlock.setType("minecraft:stone");
        const rgba = (c) => [c.red, c.green, c.blue, c.alpha].map((v) => Math.round(v * 255)).join(",");
        r.mapColor = rgba(stoneBlock.getMapColor()) + "|" + rgba(overworld.getBlock({ x: 1, y: 110, z: 1 }).getMapColor());
        world.broadcastClientMessage("test:id", "hello");
        const carried = world.getLootTableManager().getLootTable("test/carry").pools[0].entries[0].functions;
        r.carry = carried.map((f) => f.constructor.name + ":" + f.dynamicProperties + ":" + f.entityStorage).join(",");
        const banners = world.getLootTableManager().getLootTable("test/banner").pools[0].entries[0].functions;
        r.banner = banners.map((f) => f.type + ":" + f.baseColor + ":" +
            f.patterns.map((p) => p.constructor.name + "=" + p.pattern + "/" + p.color).join(";")).join(",");
    } else if (event.id === "beta:settings") {
        const rules = world.gameRules;
        r.waypoints = rules.playerWaypoints;
        rules.playerWaypoints = "Off";
        r.waypointsOff = rules.playerWaypoints;
        try {
            rules.playerWaypoints = "None";
            r.waypointsBad = "ok";
        } catch (e) {
            r.waypointsBad = e.name;
        }
        r.cheats = world.allowCheats;
        world.allowCheats = false;
        r.cheatsOff = world.allowCheats;
        try {
            world.allowCheats = 1;
            r.cheatsBad = "ok";
        } catch (e) {
            r.cheatsBad = e.name;
        }
        const player = world.getPlayers().find((p) => p.name === "Alex");
        r.splitScreen = String(player.getSplitScreenSlot());
        const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.message; } };
        const camera = player.camera;
        r.ease = [fail(() => camera.setCameraWithEase("minecraft:free", { easeTime: 1, easeType: "Linear" })),
            fail(() => camera.setCameraWithEase("minecraft:first_person", { easeTime: 1 })),
            fail(() => camera.setCameraWithEase("minecraft:free", { easeTime: -1 })),
            fail(() => camera.setCameraWithEase("minecraft:nope", {})),
            fail(() => camera.setCameraWithEase("minecraft:first_person", {})),
            fail(() => camera.setCameraWithEase("minecraft:free"))].join("|");
        const breath = overworld.getEntities({ type: "minecraft:cow" })[0].getComponent("breathable");
        const fullAir = breath.airSupply;
        breath.airSupply = 4;
        r.air = [fullAir, breath.airSupply, fail(() => { breath.airSupply = -2; }),
            fail(() => { breath.airSupply = 16; }), fail(() => { breath.airSupply = "x"; })].join("|");
        overworld.stopSound("random.click");
        overworld.stopAllSounds();
        r.stopped = "ok";
    }
    save();
});
)JS";

    std::unique_ptr<json::Value> result(ServerNetworkHandler &owner) {
        const auto it = owner.getWorldDynamicProperties().find("beta");
        require(it != owner.getWorldDynamicProperties().end(), "no result from the beta pack");
        std::unique_ptr<json::Value> parsed = json::parse(it->second.mString);
        require(parsed != nullptr && parsed->isObject(), "the beta pack wrote no JSON");
        return parsed;
    }

    void expect(const json::Value &values, const char *key, const std::string &wanted) {
        const json::Value *value = values.get(key);
        require(value != nullptr, std::string("missing result ") + key);
        const std::string actual = value->mType == json::Value::Type::Boolean ? (value->mBoolean ? "true" : "false")
                                                                              : value->string();
        require(actual == wanted, std::string(key) + ": expected \"" + wanted + "\", got \"" + actual + "\"");
    }

    ServerPlayer &addPlayer(ServerNetworkHandler &owner, Level &level, const char *name, const Vector3f &position) {
        static unsigned long long serial = 3000;
        ++serial;
        const NetworkIdentifier id(std::to_string(serial), serial);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, serial).first->second;
        player.setName(name);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(position);
        return player;
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "packs";
        writePack(packs, "beta", BETA);
        writeFile(packs / "beta" / "loot_tables" / "test" / "carry.json",
                  "{\"pools\": [{\"rolls\": 1, \"entries\": [{\"type\": \"item\", \"name\": \"minecraft:chest\","
                  " \"functions\": [{\"function\": \"carry_over_block_entity_data\", \"dynamic_properties\": true,"
                  " \"entity_storage\": true}, {\"function\": \"carry_over_block_entity_data\","
                  " \"dynamic_properties\": 1, \"entity_storage\": \"yes\"}]}]}]}");
        writeFile(packs / "beta" / "loot_tables" / "test" / "banner.json",
                  "{\"pools\": [{\"rolls\": 1, \"entries\": [{\"type\": \"item\", \"name\": \"minecraft:banner\","
                  " \"functions\": [{\"function\": \"set_banner_details\", \"type\": 0, \"base_color\": \"LIGHT_BLUE\","
                  " \"patterns\": [{\"pattern\": \"creeper\", \"color\": \"red\"}, {\"pattern\": \"bogus\"},"
                  " {\"pattern\": \"cross\", \"color\": 20}, {\"pattern\": \"skull\", \"color\": 4},"
                  " {\"pattern\": \"flow\"}, {\"pattern\": \"globe\"}, {\"pattern\": \"base\"},"
                  " {\"pattern\": \"border\"}]},"
                  " {\"function\": \"set_banner_details\", \"type\": 1, \"patterns\": [{\"pattern\": \"creeper\"}]},"
                  " {\"function\": \"set_banner_details\", \"base_color\": 7,"
                  " \"patterns\": {\"pattern\": \"bricks\", \"color\": \"black\"}}]}]}]}");

        writeFile(packs / "beta" / "items" / "release.json",
                  "{\"format_version\": \"1.21.90\", \"minecraft:item\": {\"description\": {\"identifier\":"
                  " \"test:release\"}, \"components\": {\"test:release\": {}}}}");

        ServerNetworkHandler owner("Script beta", "", 1);
        ScriptEngine &engine = owner.getScriptEngine();
        engine.bindHost(owner);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry::getInstance().load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        require(engine.loadPacks(manager.getPacks()) == 1, "the beta pack did not start");

        engine.startup();
        EntityDefinitions::initialize();
        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        ServerPlayer &player = addPlayer(owner, level, "Alex", Vector3f(0.5f, 100.0f, 0.5f));
        addPlayer(owner, level, "Sam", Vector3f(3.5f, 100.0f, 0.5f));
        engine.tick(0);

        const auto receive = [&](const Packet &packet) {
            BinaryStream stream;
            packet.writeWithHeader(stream, owner.getCodecContext());
            static_cast<NetworkHandler::Listener &>(owner).onDataReceived(player.getNetworkIdentifier(),
                                                                         stream.getBuffer());
        };
        ScriptMessagePacket message;
        message.mChannel = "test:client";
        message.mMessage = std::string("a\0b", 3);
        player.setLoginState(ServerPlayer::LoginState::StartGameSent);
        receive(message);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        receive(message);

        ServerboundPackSettingChangePacket setting;
        setting.mPackId = Uuid::fromString("00000000-0000-4000-8000-400000000001");
        setting.mPackSettingName = "test:enabled";
        setting.mPackSettingValue.mType = PackSettingValueType::Bool;
        setting.mPackSettingValue.mBoolValue = true;
        receive(setting);
        player.setOpLevel(CommandPermission::Host);
        receive(setting);
        receive(setting);
        const Uuid pack = setting.mPackId;
        setting.mPackId = Uuid(1, 1);
        setting.mPackSettingValue.mBoolValue = false;
        receive(setting);
        setting.mPackId = pack;

        setting.mPackSettingName = "test:speed";
        receive(setting);
        setting.mPackSettingValue.mType = PackSettingValueType::Float;
        setting.mPackSettingValue.mFloatValue = 5.0f;
        receive(setting);
        setting.mPackSettingValue.mFloatValue = 3.5f;
        receive(setting);

        setting.mPackSettingName = "test:mode";
        setting.mPackSettingValue.mType = PackSettingValueType::String;
        setting.mPackSettingValue.mStringValue = "unknown";
        receive(setting);
        setting.mPackSettingValue.mStringValue = "b";
        receive(setting);

        setting.mPackSettingName = "test:choices";
        setting.mPackSettingValue.mType = PackSettingValueType::StringArray;
        setting.mPackSettingValue.mStringArrayValue = {"b", "b"};
        receive(setting);
        setting.mPackSettingValue.mStringArrayValue = {"b"};
        receive(setting);
        player.setOpLevel(CommandPermission::Any);

        const BlockState stone = VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState();
        const BlockState dirt = VanillaBlocks::fromIdentifier("minecraft:dirt")->toBlockState();
        require(!engine.beforePlayerPlaceBlock(player, level, Vector3i(1, 100, 2), 1, Vector3f(0.25f, 1.0f, 0.5f),
                                               stone),
                "an uncancelled placement was cancelled");
        require(engine.beforePlayerPlaceBlock(player, level, Vector3i(1, 100, 2), 1, Vector3f(0.25f, 1.0f, 0.5f), dirt),
                "playerPlaceBlock did not cancel the placement");

        ServerActor *cow = owner.spawnActor(level, "minecraft:cow", Vector3f(0.5f, 100.0f, 2.5f));
        MobActor *mob = dynamic_cast<MobActor *>(cow);
        require(mob != nullptr, "no fixture cow");
        mob->startDefinition(owner);

        ItemStack tag = owner.createItemStack("minecraft:name_tag", 1);
        Tag display = Tag::ofCompound();
        display.putString("Name", "Bessie");
        tag.mTag = Tag::ofCompound();
        tag.mTag.put("display", display);
        player.getInventory().setItemInHand(tag);
        require(cow->onInteract(owner, player) && cow->getNameTag() == "Bessie", "the name tag did not name the cow");
        display.putString("Name", "Daisy");
        tag.mTag.put("display", display);
        player.getInventory().setItemInHand(tag);
        require(cow->onInteract(owner, player), "the second name tag did not rename the cow");

        TellCommand tell(owner);
        PlayerCommandOrigin origin(owner, player, CommandOriginData());
        require(tell.execute(origin, {"Sam", "hi"}), "tell did not deliver");
        require(!tell.execute(origin, {"Sam", "stop"}), "a cancelled tell was delivered");

        engine.emitScriptEvent("beta:weather", "");
        engine.emitScriptEvent("beta:thunder", "");
        engine.emitScriptEvent("beta:weather", "");
        for (int tick = 0; tick < 21; ++tick)
            owner.tickWeather();
        engine.emitScriptEvent("beta:weather", "");
        for (int tick = 0; tick < 79; ++tick)
            owner.tickWeather();
        engine.emitScriptEvent("beta:weather", "");

        require(owner.getProperties().getAllowCheats(), "the fixture starts without cheats");
        engine.emitScriptEvent("beta:settings", "");
        // a swamp hut whose piece sits four blocks over the box its start was made with
        LevelChunk *hutChunk = level.peekChunkPtr(0, 0);
        require(hutChunk != nullptr, "the fixture chunk is not resident");
        hutChunk->getStructureBounds().addStart("minecraft:swamp_hut", -3, {0, 64, 0, 6, 70, 8}, {{0, 68, 0, 6, 74, 8}},
                                                ChunkStructureBounds::chunkBox(0, 0, level.getMinY(), level.getMaxY()));
        engine.emitScriptEvent("beta:boxes", "");
        require(!owner.getProperties().getAllowCheats(), "allowCheats did not turn cheats off");
        const GameRules::Rule *waypoints = level.getGameRules().find("playerwaypoints");
        require(waypoints != nullptr && waypoints->mIntValue == 0, "playerWaypoints did not reach the game rule");

        level.setBlock(Vector3i(0, 99, 0), stone, false);
        engine.emitScriptEvent("beta:namespaces", "");
        engine.emitScriptEvent("beta:shulker", "");
        engine.emitScriptEvent("beta:sound", "");
        engine.emitScriptEvent("beta:music", "");

        // a frame two wide and three high, lit from inside by the player
        const BlockState obsidian = VanillaBlocks::fromIdentifier("minecraft:obsidian")->toBlockState();
        for (int32_t x = 5; x <= 6; ++x) {
            level.setBlock(Vector3i(x, 99, 8), obsidian, false);
            level.setBlock(Vector3i(x, 103, 8), obsidian, false);
        }
        for (int32_t y = 100; y <= 102; ++y) {
            level.setBlock(Vector3i(4, y, 8), obsidian, false);
            level.setBlock(Vector3i(7, y, 8), obsidian, false);
        }
        require(FireSystem::ignite(owner, level, Vector3i(5, 100, 8), true, &player), "the portal frame did not light");

        ItemStack release;
        release.mDefinition = owner.getItemDefinitions().getDefinition("test:release");
        release.mCount = 1;
        require(release.mDefinition != nullptr, "the custom item was not registered");
        engine.onItemStopUse(player, release, 7, true);
        engine.onItemStopUse(player, release, 3, false);

        owner.changePlayerDimension(player, DimensionType::Nether, Vector3f(0.5f, 80.0f, 0.5f));
        owner.changePlayerLevel(player, level, Vector3f(0.5f, 100.0f, 0.5f), DimensionChangeCause::TeleportCommand);
        owner.onPlayerDimensionChangeAck(player);

        Level &nether = world.getLevel(DimensionType::Nether);
        nether.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const BlockState air = VanillaBlocks::AIR().toBlockState();
        nether.setBlockState(2, 80, 2, air);
        nether.setBlockState(2, 81, 2, air);
        const Vector3f departure = player.getPosition();
        const Vector3f facing(1.0f, 2.0f, 2.0f);
        const Vector3f arrival(2.5f, 80.0f, 2.5f);
        player.setRotation(facing);
        bool cancel = true;
        const Vector3f respawn(5.5f, 100.0f, 6.5f);
        auto &changeDimension = owner.getEventBus().before().mPlayerChangeDimension;
        const uint32_t subscription = changeDimension.subscribe([&](PlayerLevelChangeBeforeEvent &event) {
            if (&event.mPlayer != &player)
                return;
            if (&event.mDestination == &nether)
                event.setCancelled(cancel);
            else if (&event.mDestination == &level)
                event.mPosition = respawn;
        });
        engine.emitScriptEvent("beta:tryTeleport", "");
        require(player.isIn(level) && player.getPosition() == departure && player.getRotation() == facing,
                "tryTeleport changed the player despite the veto");
        cancel = false;
        engine.emitScriptEvent("beta:tryTeleport", "");
        require(player.isIn(nether) && player.getPosition() == arrival && player.getRotation() == Vector3f(10, 20, 20),
                "tryTeleport did not move and turn the player when allowed");
        owner.onPlayerDimensionChangeAck(player);

        player.setSpawnPosition(Vector3i(3, 100, 4), DimensionType::Overworld, world.getName());
        player.setHealth(0.0f);
        player.setDead(true);
        RespawnPacket respawnRequest;
        respawnRequest.mState = RespawnPacket::State::ClientReady;
        respawnRequest.handle(player.getNetworkIdentifier(), owner);
        require(player.isIn(level) && !player.isDead() && player.getPosition() == respawn,
                "respawn overwrote the position set by the dimension-change listener");
        owner.onPlayerDimensionChangeAck(player);
        require(player.getPosition() == respawn, "the dimension acknowledgement moved the respawn back");
        changeDimension.unsubscribe(subscription);

        const std::unique_ptr<json::Value> r = result(owner);
        expect(*r, "initialSettings", R"({"test:enabled":false,"test:speed":2,"test:mode":"a","test:choices":["a"]})");
        expect(*r, "messages", R"([["test:client","a\u0000b","Alex",true]])");
        expect(*r, "settingChanges",
               R"([["test:enabled",true,true,true],["test:speed",3.5,3.5,true],["test:mode","b","b",true],)"
               R"(["test:choices",["b"],["b"],true]])");
        expect(*r, "portal", "minecraft:overworld:5,100,8:Alex;");
        expect(*r, "release", "test:release:7:Alex;");
        expect(*r, "travel",
               "Alex:minecraft:nether:Unknown;Alex:minecraft:overworld:TeleportCommand;"
               "Alex:minecraft:nether:Unknown;Alex:minecraft:overworld:PlayerRespawn;");
        expect(*r, "tryTeleport", "false:1:2;true:10:20;");
        expect(*r, "respawnTravel", "5.5,100,6.5;");
        expect(*r, "respawnLocation", "5.5,100,6.5;");
        expect(*r, "namespaces", "true|false|false|true|true|false|true|false");
        expect(*r, "precise",
               "undefined|minecraft:stone|InvalidArgumentError:maxDistance must be greater than or equal to zero|0|"
               "undefined");
        expect(*r, "shulker", "27|5|minecraft:diamond|true");
        expect(*r, "sound",
               "true|true|Error:Dimension::playSound: Broadcast sound currently cannot be attached to an entity.");
        expect(*r, "music", "SoundInstance|record.cat|undefined|true|undefined|undefined");
        expect(*r, "events",
               "place:minecraft:stone:Up:0.25:1,100,2:Alex:minecraft:overworld;"
               "place:minecraft:dirt:Up:0.25:1,100,2:Alex:minecraft:overworld;"
               "named:minecraft:cow:Bessie:undefined:Alex;named:minecraft:cow:Daisy:Bessie:Alex;"
               "beforeChat:hi:Sam;chat:hi:Sam;beforeChat:stop:Sam;");
        expect(*r, "itemAttack", "undefined");
        expect(*r, "weather", "Clear,Clear,Rain,Thunder");
        expect(*r, "netherWeather", "Clear");
        expect(*r, "waypoints", "Everyone");
        expect(*r, "waypointsOff", "Off");
        expect(*r, "waypointsBad", "TypeError");
        expect(*r, "cheats", "true");
        expect(*r, "cheatsOff", "false");
        expect(*r, "cheatsBad", "TypeError");
        expect(*r, "stopped", "ok");
        // a cow holds 15 s of air, suffocate_time 0
        expect(*r, "air",
               "15|4|PropertyOutOfBoundsError:Unsupported or out of bounds value set on Property: airSupply, Value: -2, "
               "Property bounds: [0, 15]|PropertyOutOfBoundsError:Unsupported or out of bounds value set on Property: "
               "airSupply, Value: 16, Property bounds: [0, 15]|TypeError:Native type conversion failed.");
        expect(*r, "splitScreen", "undefined");
        expect(*r, "boxes",
               "-2,-1,0>3,4,1|-3,-2,-2>4,5,3|true|false|-2,-1,0>6,6,6|4,4,4|1,1,1>3,4,1|undefined|6,6,2|true|true|false|"
               "true|false|-1,-3,0>4,2,1");
        expect(*r, "volumeBox", "-1,3,1>2,5,4");
        expect(*r, "emptyBox", "Error:Cannot get bounding box of empty block volume.");
        expect(*r, "boxCtor", "ReferenceError");
        expect(*r, "enums", "Any:Hang");
        expect(*r, "structures",
               "[\"minecraft:swamp_hut\"]|[]|LocationOutOfWorldBoundariesError|LocationInUnloadedChunkError");
        expect(*r, "mapColor", "112,112,112,255|0,0,0,0");
        expect(*r, "carry",
               "CarryOverBlockEntityDataFunction:true:true,CarryOverBlockEntityDataFunction:false:false");
        expect(*r, "banner",
               "0:lightBlue:BannerPattern=creeper/red;BannerPattern=cross/white;BannerPattern=skull/blue;"
               "BannerPattern=flow/white;BannerPattern=globe/white;BannerPattern=base/white,1:white:,0:silver:"
               "BannerPattern=bricks/black");
        expect(*r, "ease",
               "ok|Error:The camera preset selected is not an allowed ease target.|Error:Easing time cannot be less "
               "than 0.|Error:Invalid camera preset!|ok|TypeError:Native type conversion failed.");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-beta-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Script beta regression failed: " << error.what() << '\n';
        result = 1;
    }
    CustomContentRegistry::getInstance().reset();
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

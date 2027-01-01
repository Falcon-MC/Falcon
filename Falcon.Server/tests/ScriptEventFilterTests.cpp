#include "Core/Event/EventBus.h"
#include "Core/Json/Json.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Scripting/WorldClockSystem.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

class ServerTickProbe {
public:
    static void loadPlayer(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner._loadPlayerData(player);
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

    void writePack(const std::filesystem::path &root, const std::string &name, const std::string &version,
                   const std::string &script) {
        const char *id = version == "beta" ? "03" : version[0] == '2' ? "02" : "01";
        writeFile(root / name / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"" + name
                          + "\", \"uuid\": \"00000000-0000-4000-8000-5000000000" + id
                          + "\", \"version\": [1, 0, 0], \"min_engine_version\": [1, 21, 0]},"
                            " \"modules\": [{\"type\": \"script\", \"language\": \"javascript\","
                            " \"uuid\": \"00000000-0000-4000-9000-5000000000"
                          + id
                          + "\", \"entry\": \"scripts/main.js\", \"version\": [1, 0, 0]}],"
                            " \"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \""
                          + version + "\"}]}\n");
        writeFile(root / name / "scripts" / "main.js", script);
    }

    // each subscription logs its tag; the filters decide which tags appear
    const char *const STABLE2 = R"JS(
import { world, system } from "@minecraft/server";

const r = { events: "" };
const log = (tag) => { r.events += tag + ";"; world.setDynamicProperty("filters", JSON.stringify(r)); };
const on = (signal, tag, options) => signal.subscribe(() => log(tag), options);
const after = world.afterEvents;
const before = world.beforeEvents;

system.afterEvents.scriptEventReceive.subscribe((e) => {
    if (e.id !== "filters:arm")
        return;
    const player = world.getPlayers()[0];
    on(after.entityDie, "dieCow", { entityTypes: ["cow"] });
    on(after.entityDie, "diePlayer", { entities: [player] });
    on(after.entityDie, "dieNone", { entityTypes: ["minecraft:pig"] });
    on(after.entityHurt, "hurtMagic", { allowedDamageCauses: ["magic"] });
    on(after.entityHurt, "hurtFall", { allowedDamageCauses: ["fall"] });
    on(after.entityHurt, "hurtPlayer", { entityFilter: { type: "minecraft:player" } });
    on(before.entityHurt, "beforeHurtCow", { entityFilter: { type: "minecraft:cow" }, allowedDamageCauses: ["magic"] });
    on(before.entityHurt, "beforeHurtFall", { allowedDamageCauses: ["fall"] });
    on(after.entityHitEntity, "hitByPlayer", { entityTypes: ["minecraft:player"] });
    on(after.entityHitEntity, "hitByCow", { entityTypes: ["minecraft:cow"] });
    on(after.entityHitBlock, "hitBlock", { entities: [player] });
    on(after.entityStartSneaking, "sneakPlayer", { entityFilter: { type: "minecraft:player" } });
    on(after.entityStartSneaking, "sneakCow", { entityFilter: { type: "minecraft:cow" } });
    on(after.entityTamed, "tamedByPlayer", { tamingEntityFilter: { type: "minecraft:player" } });
    on(after.entityTamed, "tamedByCow", { tamingEntityFilter: { type: "minecraft:cow" } });
    on(after.dataDrivenEntityTrigger, "triggerGrow", { eventTypes: ["minecraft:ageable_grow_up"] });
    on(after.dataDrivenEntityTrigger, "triggerOther", { eventTypes: ["minecraft:become_angry"] });
    on(after.entityRemove, "removeCow", { entityTypes: ["minecraft:cow"] });
    on(after.entityRemove, "removePig", { entityTypes: ["minecraft:pig"] });
    on(after.entityItemDrop, "dropDiamond", { itemFilter: { includeTypes: ["diamond"] } });
    on(after.entityItemDrop, "dropStone", { itemFilter: { includeTypes: ["minecraft:stone"] } });
    on(after.entityHeal, "healRegen", { allowedHealCauses: ["Regeneration"] });
    on(after.entityHeal, "healTotem", { allowedHealCauses: ["TotemOfUndying"] });
    on(after.playerButtonInput, "jumpPressed", { buttons: ["Jump"], state: "Pressed" });
    on(after.playerButtonInput, "sneakButton", { buttons: ["Sneak"] });
    on(after.playerButtonInput, "released", { state: "Released" });
    on(after.playerSwingStart, "swingEmpty", { heldItemOption: "NoItem", swingSource: "Attack" });
    on(after.playerSwingStart, "swingHolding", { heldItemOption: "AnyItem" });
    on(after.playerSwingStart, "swingBuild", { swingSource: "Build" });
    on(after.playerHotbarSelectedSlotChange, "slotFour", { allowedSlots: [4] });
    on(after.playerHotbarSelectedSlotChange, "slotOne", { allowedSlots: [1] });
    on(after.playerBreakBlock, "breakStone", { blockTypes: ["stone"] });
    on(after.playerBreakBlock, "breakDirt", { blockTypes: ["minecraft:dirt"] });
    on(after.playerBreakBlock, "breakLogX",
        { permutations: [BlockPermutation.resolve("minecraft:oak_log", { pillar_axis: "x" })] });
    on(after.playerBreakBlock, "breakLogY", { permutations: [BlockPermutation.resolve("minecraft:oak_log")] });
    // dynamic properties stay read-only in a before event: the next after event writes the tag
    before.playerBreakBlock.subscribe((e) => {
        if (e.itemStack)
            r.events += "holding" + e.itemStack.typeId + ";";
    });
    after.playerBreakBlock.subscribe((e) => {
        if (e.itemStackBeforeBreak)
            log("tool" + e.itemStackBeforeBreak.typeId + (e.itemStackAfterBreak ? "Kept" : "Gone"));
    });
    on(after.playerPlaceBlock, "placeStone", { permutations: [BlockPermutation.resolve("minecraft:stone")] });
    on(after.playerPlaceBlock, "placeDirt", { permutations: [BlockPermutation.resolve("minecraft:dirt")] });
    on(after.effectAdd, "effectPlayer", { entityTypes: ["player"] });
    on(after.effectAdd, "effectCow", { entityTypes: ["cow"] });
    after.entityDie.subscribe(({ deadEntity, damageSource }) => {
        const killer = damageSource.damagingEntity;
        if (!killer)
            return;
        const kills = world.scoreboard.addObjective("kills", "Kills");
        kills.addScore(killer, 1);
        log([killer.name, deadEntity.name, kills.getScore(killer), kills.hasParticipant(deadEntity) ? 1 : 0].join(","));
    });
    log("armed");
});
)JS";

    // 1.x hands EntityEventOptions to entityHurt
    const char *const STABLE1 = R"JS(
import { world, system } from "@minecraft/server";

let events = "";
system.afterEvents.scriptEventReceive.subscribe((e) => {
    if (e.id !== "filters:arm")
        return;
    world.afterEvents.entityHurt.subscribe(() => { events += "hurtCow;"; world.setDynamicProperty("legacy", events); },
        { entityTypes: ["minecraft:cow"] });
    world.afterEvents.entityHurt.subscribe(() => { events += "hurtPig;"; world.setDynamicProperty("legacy", events); },
        { entityTypes: ["minecraft:pig"] });
});
)JS";

    const char *const SUBSCRIPTIONS = R"JS(
import { world, system, BlockPermutation, ItemTypes } from "@minecraft/server";

const after = world.afterEvents;
const receive = system.afterEvents.scriptEventReceive;
let events = "";
const log = (entry) => {
    events += entry + ";";
    world.setDynamicProperty("subscriptions", events);
};
const block = (event) => log(event.brokenBlockPermutation ? "break" : "place");
const receiveNamespace = ({ id }) => log(id);
const clockMarker = ({ clock, timeMarker }) => log(clock.name + "/" + timeMarker.name);

system.beforeEvents.startup.subscribe(({ worldClockRegistry }) => {
    worldClockRegistry.registerClock("filters:a", { timeMarkers: [
        { name: "filters:mark", time: 10 },
        { name: "filters:other", time: 11 },
    ] });
    worldClockRegistry.registerClock("filters:b", { timeMarkers: [{ name: "filters:mark", time: 20 }] });
});

receive.subscribe(({ id }) => {
    if (id === "filters:remove") {
        log(after.playerBreakBlock.unsubscribe(block) === undefined ? "removed" : "bad return");
        receive.unsubscribe(receiveNamespace);
        after.worldClockOnTimeMarker.unsubscribe(clockMarker);
        return;
    }
    if (id === "filters:reset-clock") {
        after.worldClockOnTimeMarker.unsubscribe(clockMarker);
        after.worldClockOnTimeMarker.subscribe(clockMarker);
        return;
    }
    if (id !== "filters:subscriptions")
        return;

    const types = ["stone"];
    const options = Object.create({ blockTypes: types });
    log(after.playerBreakBlock.subscribe(block, options) === block ? "armed" : "bad identity");
    types[0] = "dirt";
    after.playerPlaceBlock.subscribe(block, { permutations: [BlockPermutation.resolve("dirt")] });

    const namespaces = ["first"];
    receive.subscribe(receiveNamespace, { namespaces });
    namespaces[0] = "third";
    receive.subscribe(receiveNamespace, { namespaces: ["second"] });
    receive.subscribe(() => log("empty namespace filter"), { namespaces: [] });

    const slot = after.playerHotbarSelectedSlotChange;
    const later = () => log("later");
    const added = () => log("added");
    const changeListeners = () => {
        slot.unsubscribe(changeListeners);
        slot.unsubscribe(later);
        slot.subscribe(added, { allowedSlots: [4] });
        throw new Error("expected exception after changing subscriptions");
    };
    slot.subscribe(changeListeners, { allowedSlots: [4] });
    slot.subscribe(later, { allowedSlots: [4] });
    slot.subscribe(later, { allowedSlots: [1] });
    try {
        slot.subscribe(() => log("failed subscription"), {
            get allowedSlots() { throw new Error("invalid slot filter"); },
        });
        log("missing filter error");
    } catch (error) {
        // the game does not tell the error of the getter
        if (!error.message.startsWith("Native type conversion failed."))
            throw error;
    }

    const itemFilter = { includeTypes: [ItemTypes.get("diamond")] };
    after.entityItemPickup.subscribe(({ entity }) => {
        log("pickup");
        entity.addEffect("minecraft:jump_boost", 40);
    }, { itemFilter });
    itemFilter.includeTypes[0] = ItemTypes.get("stone");
    after.effectAdd.subscribe(() => log("effect"), { entityTypes: ["player"] });
    after.effectAdd.subscribe(() => log("wrong effect"), { entityTypes: ["cow"] });

    const a = { clock: "filters:a", timeMarker: "filters:mark" };
    after.worldClockOnTimeMarker.subscribe(() => { world.getClock("filters:b").time = 20; }, a);
    after.worldClockOnTimeMarker.subscribe(clockMarker, a);
    after.worldClockOnTimeMarker.subscribe(clockMarker, { clock: "filters:b", timeMarker: "filters:mark" });
});
)JS";

    std::string result(ServerNetworkHandler &owner, const char *key) {
        const auto it = owner.getWorldDynamicProperties().find(key);
        require(it != owner.getWorldDynamicProperties().end(), std::string("no result under ") + key);
        return it->second.mString;
    }

    void runSubscriptionRegressions(ServerNetworkHandler &owner, ScriptEngine &engine, Level &level,
                                    ServerPlayer &player) {
        std::string expected;
        const auto expect = [&](const char *added) {
            expected += added;
            const std::string actual = result(owner, "subscriptions");
            require(actual == expected, "subscriptions: expected \"" + expected + "\", got \"" + actual + "\"");
        };
        const Vector3i position(1, 100, 1);
        const auto breakBlock = [&](const char *type) {
            PlayerBreakBlockAfterEvent event(player, position, type);
            owner.getEventBus().after().mPlayerBreakBlock.emit(event);
        };
        const auto placeBlock = [&](const char *type) {
            level.setBlock(position, VanillaBlocks::fromIdentifier(type)->toBlockState(), false);
            PlayerPlaceBlockAfterEvent event(player, position, type);
            owner.getEventBus().after().mPlayerPlaceBlock.emit(event);
        };
        const auto selectSlot = [&](int slot) {
            PlayerHotbarSelectedSlotChangeAfterEvent event(player, slot, 0, "");
            owner.getEventBus().after().mPlayerHotbarSelectedSlotChange.emit(event);
        };

        engine.emitScriptEvent("filters:subscriptions", "");
        expect("armed;");
        breakBlock("minecraft:dirt");
        placeBlock("minecraft:stone");
        expect("");
        breakBlock("minecraft:stone");
        placeBlock("minecraft:dirt");
        expect("break;place;");

        engine.emitScriptEvent("third:miss", "");
        engine.emitScriptEvent("first:hit", "");
        engine.emitScriptEvent("second:hit", "");
        expect("first:hit;second:hit;");

        selectSlot(4);
        expect("later;");
        selectSlot(4);
        expect("added;");
        selectSlot(1);
        expect("later;");

        engine.onEntityItemPickup(player, owner.createItemStack("minecraft:stone", 1));
        expect("");
        engine.onEntityItemPickup(player, owner.createItemStack("minecraft:diamond", 1));
        expect("pickup;effect;");

        auto &clocks = engine.worldClocks();
        WorldClock *a = clocks.find("filters:a");
        WorldClock *b = clocks.find("filters:b");
        require(a != nullptr && b != nullptr, "the clock filter fixtures were not registered");
        clocks.setTime(*a, 11);
        expect("");
        clocks.setTime(*a, 10);
        expect("filters:b/filters:mark;filters:a/filters:mark;");

        engine.emitScriptEvent("filters:remove", "");
        expect("removed;");
        breakBlock("minecraft:stone");
        placeBlock("minecraft:stone");
        engine.emitScriptEvent("first:miss", "");
        clocks.setTime(*a, 9);
        clocks.setTime(*a, 10);
        expect("");
        placeBlock("minecraft:dirt");
        engine.emitScriptEvent("second:again", "");
        clocks.setTime(*b, 19);
        clocks.setTime(*b, 20);
        expect("place;second:again;filters:b/filters:mark;");

        engine.emitScriptEvent("filters:reset-clock", "");
        clocks.setTime(*a, 11);
        clocks.setTime(*b, 19);
        clocks.setTime(*b, 20);
        expect("filters:a/filters:other;filters:b/filters:mark;");
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "packs";
        std::string stable2 = STABLE2;
        stable2.replace(stable2.find("{ world, system }"), 17, "{ world, system, BlockPermutation }");
        writePack(packs, "filters", "2.11.0", stable2);
        writePack(packs, "legacy", "1.19.0", STABLE1);
        writePack(packs, "subscriptions", "beta", SUBSCRIPTIONS);

        ServerNetworkHandler owner("Script filters", "", 1);
        ScriptEngine &engine = owner.getScriptEngine();
        engine.bindHost(owner);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry::getInstance().load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        require(engine.loadPacks(manager.getPacks()) == 3, "the filter packs did not start");

        engine.startup();
        EntityDefinitions::initialize();
        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        player.setName("Alex");
        player.setUniqueId(owner.allocateActorUniqueId());
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        ServerActor *cow = owner.spawnActor(level, "minecraft:cow", Vector3f(0.5f, 100.0f, 2.5f));
        MobActor *mob = dynamic_cast<MobActor *>(cow);
        require(mob != nullptr, "no fixture cow");
        mob->startDefinition(owner);
        engine.tick(0);
        engine.emitScriptEvent("filters:arm", "");

        const ActorDamageSource magic = ActorDamageSource::environment("death.attack.magic", "Alex");
        engine.onEntityDie(*cow, magic);
        engine.onEntityDie(player, magic);
        engine.onEntityHurt(*cow, 1.0f, magic);
        engine.onEntityHurt(player, 1.0f, magic);
        float damage = 1.0f;
        engine.beforeEntityHurt(*cow, damage, magic);
        engine.beforeEntityHurt(player, damage, magic);
        engine.onEntityHitEntity(player, *cow);
        engine.onEntityHitBlock(player, Vector3i(0, 99, 0), 1);
        engine.onEntityHitBlock(*cow, Vector3i(0, 99, 0), 1);
        engine.onEntitySneak(player, true);
        engine.onEntityTamed(*cow, player);
        engine.onDataDrivenEntityTrigger(*mob, "minecraft:ageable_grow_up", {}, {});
        const Vector3f dropPosition(0.5f, 100.0f, 1.5f);
        const ItemStack diamond = owner.createItemStack("minecraft:diamond", 1);
        auto &itemSpawn = owner.getEventBus().before().mItemSpawn;
        const auto veto = itemSpawn.subscribe([](ItemSpawnBeforeEvent &event) { event.cancel(); });
        require(owner.dropItem(level, dropPosition, diamond, Vector3f(), 0, &player) == nullptr,
                "a cancelled throw created an item");
        itemSpawn.unsubscribe(veto);
        require(owner.dropItem(level, dropPosition, diamond, Vector3f(), 0, &player) != nullptr,
                "no fixture item entity");
        player.setHealth(10.0f);
        player.heal(2.0f, HealCause::Regeneration);
        engine.onPlayerButtonInput(player, "Jump", true);
        engine.onPlayerButtonInput(player, "Jump", false);
        player.getInventory().setItemInHand(ItemStack::air());
        engine.onPlayerSwingStart(player, "Attack");
        PlayerHotbarSelectedSlotChangeAfterEvent slot(player, 4, 0, "");
        owner.getEventBus().after().mPlayerHotbarSelectedSlotChange.emit(slot);
        PlayerBreakBlockAfterEvent broken(player, Vector3i(0, 99, 0), "minecraft:stone");
        owner.getEventBus().after().mPlayerBreakBlock.emit(broken);
        // the broken block keeps its states: an x log is not the default y one
        BlockState log = VanillaBlocks::fromIdentifier("minecraft:oak_log")->toBlockState();
        log.mStates.putString("pillar_axis", "x");
        PlayerBreakBlockAfterEvent brokenLog(player, Vector3i(0, 99, 0), log);
        owner.getEventBus().after().mPlayerBreakBlock.emit(brokenLog);
        player.getInventory().setItemInHand(owner.createItemStack("minecraft:shears", 1));
        PlayerBreakBlockBeforeEvent breaking(player, Vector3i(0, 99, 0));
        owner.getEventBus().before().mPlayerBreakBlock.emit(breaking);
        // the last use wore the tool out: nothing left in the hand after the break
        PlayerBreakBlockAfterEvent wornOut(player, Vector3i(0, 99, 0), "minecraft:stone");
        wornOut.mItemBeforeBreak = player.getInventory().getItemInHand();
        player.getInventory().setItemInHand(ItemStack::air());
        owner.getEventBus().after().mPlayerBreakBlock.emit(wornOut);
        level.setBlock(Vector3i(1, 100, 1), VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState(), false);
        PlayerPlaceBlockAfterEvent placed(player, Vector3i(1, 100, 1), "minecraft:stone");
        owner.getEventBus().after().mPlayerPlaceBlock.emit(placed);
        MobEffectInstance speed;
        speed.mId = MobEffectId::Speed;
        speed.mDuration = 40;
        engine.onEffectAdd(player, speed);
        owner.removeActor(cow->getUniqueId());

        const std::unique_ptr<json::Value> parsed = json::parse(result(owner, "filters"));
        require(parsed != nullptr && parsed->get("events") != nullptr, "the filter pack wrote no JSON");
        const std::string events = parsed->get("events")->string();
        const std::string wanted =
                "armed;dieCow;diePlayer;hurtMagic;hurtMagic;hurtPlayer;beforeHurtCow;hitByPlayer;"
                "hitBlock;sneakPlayer;tamedByPlayer;triggerGrow;dropDiamond;healRegen;jumpPressed;"
                "released;swingEmpty;slotFour;breakStone;breakLogX;holdingminecraft:shears;breakStone;"
                "toolminecraft:shearsGone;placeStone;effectPlayer;removeCow;";
        require(events == wanted, "filtered events: expected \"" + wanted + "\", got \"" + events + "\"");
        require(result(owner, "legacy") == "hurtCow;", "1.x entityHurt ignored its entityTypes");

        // the client animates every swing, then sends the input of the tick: each swing reaches the scripts once
        size_t seen = events.size();
        const auto logged = [&]() {
            const std::string all = json::parse(result(owner, "filters"))->get("events")->string();
            const std::string added = all.substr(seen);
            seen = all.size();
            return added;
        };
        const auto swing = [&](const char *source) {
            AnimatePacket packet;
            packet.mAction = AnimatePacket::Action::SwingArm;
            packet.mRuntimeActorId = player.getRuntimeId();
            packet.mSwingSource = source;
            packet.handle(id, owner);
        };
        const auto input = [&](bool missed) {
            PlayerAuthInputPacket packet;
            packet.mPosition = Vector3f(0.5f, 101.62f, 0.5f);
            if (missed)
                packet.mInputData = {(int32_t) PlayerAuthInputData::MissedSwing};
            MovementHandler::handlePlayerAuthInput(owner, id, player, packet);
        };
        player.setLastChunkPosition(0, 0);
        player.setGameType((int32_t) GameType::Adventure);
        swing("attack");
        require(logged().empty(), "an attack swing did not wait for its input");
        input(false);
        require(logged() == "swingEmpty;", "a swing at a block in adventure was not reported");
        input(false);
        require(logged().empty(), "one swing at a block was reported twice");
        swing("attack");
        input(true);
        require(logged() == "swingEmpty;", "a missed swing was not reported once");
        swing("build");
        input(false);
        require(logged() == "swingBuild;", "a building swing was not reported once");

        ServerActor *target = owner.spawnActor(level, "minecraft:cow", Vector3f(0.5f, 100.0f, 2.5f));
        require(target != nullptr, "no cow to hit");
        player.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        swing("attack");
        player.attackActor(owner, target->getRuntimeId());
        input(false);
        require(logged() == "swingEmpty;hitByPlayer;", "a swing at an entity was not reported once");

        // a player file can outlive the world whose counter gave it its id
        const NetworkIdentifier other("returning", 2);
        ServerPlayer &victim = owner.getPlayers().try_emplace(other, other, 1002).first->second;
        victim.setName("Steve");
        Tag data = Tag::ofCompound();
        data.putLong("UniqueID", player.getUniqueId());
        data.putString(ServerPlayer::TAG_LEVEL, world.getName());
        require(owner.getPlayerDataProvider().savePlayerData("Steve", "", data), "could not save Steve");
        ServerTickProbe::loadPlayer(owner, victim);
        victim.setLoginState(ServerPlayer::LoginState::Spawned);
        victim.setGameType((int32_t) GameType::Survival);
        victim.setHealth(1.0f);
        require(player.attackActor(owner, victim.getRuntimeId(), false) && victim.isDead(), "the hit was not fatal");
        const std::string death = logged();
        require(death.find("Alex,Steve,1,0;") != std::string::npos, "wrong PvP kill credit: " + death);

        const int64_t ahead = owner.allocateActorUniqueId() + 2;
        data.putLong("UniqueID", ahead);
        require(owner.getPlayerDataProvider().savePlayerData("Steve", "", data), "could not update Steve");
        ServerTickProbe::loadPlayer(owner, victim);
        require(victim.getUniqueId() == ahead && owner.allocateActorUniqueId() != ahead,
                "a restored player id was reused by the next spawn");

        runSubscriptionRegressions(owner, engine, level, player);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-filters-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Script event filter regression failed: " << error.what() << '\n';
        result = 1;
    }
    CustomContentRegistry::getInstance().reset();
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

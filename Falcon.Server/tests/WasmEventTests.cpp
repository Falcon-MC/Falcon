#include "Core/Event/EventBus.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/WasmPlugin.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

namespace {
    constexpr std::string_view NO_CALLBACK = R"((module
      (import "falcon:plugin/events@1.2.0" "subscribe" (func $subscribe (param i32 i32 i32) (result i64)))
      (import "falcon:plugin/events@1.2.0" "subscribe-custom-event"
        (func $subscribe-custom (param i32 i32 i32 i32) (result i64)))
      (memory (export "memory") 1)
      (data (i32.const 16) "test")
      (func (export "falcon:plugin/plugin@1.2.0#on-enable") (result i32)
        (i32.and
          (i64.eqz (call $subscribe (i32.const 23) (i32.const 2) (i32.const 0)))
          (i64.eqz (call $subscribe-custom (i32.const 16) (i32.const 4) (i32.const 2) (i32.const 0)))))))";

    constexpr std::string_view EVENTS = R"((module
      (import "falcon:plugin/events@1.2.0" "subscribe" (func $subscribe (param i32 i32 i32) (result i64)))
      (import "falcon:plugin/events@1.2.0" "subscribe-custom-event"
        (func $subscribe-custom (param i32 i32 i32 i32) (result i64)))
      (import "falcon:plugin/events@1.2.0" "unsubscribe" (func $unsubscribe (param i64)))
      (import "falcon:plugin/events@1.2.0" "fire-custom-event" (func $fire (param i32 i32 i32 i32 i32 i32)))
      (import "falcon:plugin/event@1.2.0" "event-type" (func $kind (result i32)))
      (import "falcon:plugin/event@1.2.0" "event-set-cancelled" (func $cancel (param i32)))
      (import "falcon:plugin/event@1.2.0" "event-entity" (func $event-entity (param i32)))
      (import "falcon:plugin/event@1.2.0" "event-target" (func $event-target (param i32)))
      (import "falcon:plugin/event@1.2.0" "event-name" (func $name (param i32)))
      (import "falcon:plugin/event@1.2.0" "event-data" (func $data (param i32)))
      (import "falcon:plugin/event@1.2.0" "event-set-data" (func $set-data (param i32 i32)))
      (import "falcon:plugin/server@1.2.0" "server-entity" (func $lookup (param i64 i32)))
      (import "falcon:plugin/entities@1.2.0" "entity-type" (func $type (param i64 i32)))
      (import "falcon:plugin/entities@1.2.0" "entity-runtime-id" (func $id (param i64) (result i64)))
      (import "falcon:plugin/entities@1.2.0" "entity-level" (func $level (param i64 i32)))
      (import "falcon:plugin/entities@1.2.0" "entity-position" (func $position (param i64 i32)))
      (import "falcon:plugin/entities@1.2.0" "item-entity-item" (func $item (param i64 i32)))
      (import "falcon:plugin/items@1.2.0" "item-count" (func $count (param i32) (result i32)))
      (import "falcon:plugin/types@1.2.0" "[resource-drop]item" (func $drop (param i32)))
      (import "falcon:plugin/types@1.2.0" "[resource-drop]level" (func $drop-level (param i32)))
      (memory (export "memory") 1)
      (data (i32.const 128) "x\00y")
      (data (i32.const 144) "a\00b")
      (data (i32.const 160) "c\00d")
      (data (i32.const 176) "minecraft:pig")
      (data (i32.const 192) "minecraft:item")
      (global $next (mut i32) (i32.const 1024))
      (global $first (mut i64) (i64.const 0))
      (global $second (mut i64) (i64.const 0))
      (global $spawn (mut i64) (i64.const 0))
      (global $ground (mut i64) (i64.const 0))
      (global $kept (mut i64) (i64.const 0))
      (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
        (local $address i32)
        (local.set $address (global.get $next))
        (global.set $next (i32.add (local.get $address) (local.get 3)))
        (local.get $address))
      (func $assert (param $condition i32)
        (if (i32.eqz (local.get $condition)) (then unreachable)))
      (func $string-is (param $record i32) (param $bytes i32) (param $size i32)
        (local $address i32)
        (local $index i32)
        (call $assert (i32.eq (i32.load offset=4 (local.get $record)) (local.get $size)))
        (local.set $address (i32.load (local.get $record)))
        (block $done (loop $compare
          (br_if $done (i32.eq (local.get $index) (local.get $size)))
          (call $assert (i32.eq
            (i32.load8_u (i32.add (local.get $address) (local.get $index)))
            (i32.load8_u (i32.add (local.get $bytes) (local.get $index)))))
          (local.set $index (i32.add (local.get $index) (i32.const 1)))
          (br $compare))))
      (func $listen (param $kind i32)
        (call $assert (i64.ne (call $subscribe (local.get $kind) (i32.const 2) (i32.const 0)) (i64.const 0))))
      (func $assert-entity (param $entity i64) (param $type-name i32) (param $type-size i32)
        (call $lookup (local.get $entity) (i32.const 32))
        (call $assert (i32.eq (i32.load8_u (i32.const 32)) (i32.const 1)))
        (call $assert (i64.eq (local.get $entity) (i64.load (i32.const 40))))
        (call $assert (i64.eq (local.get $entity) (call $id (local.get $entity))))
        (call $type (local.get $entity) (i32.const 32))
        (call $string-is (i32.const 32) (local.get $type-name) (local.get $type-size)))
      (func $assert-item (param $entity i64) (param $expected-count i32)
        (local $handle i32)
        (call $assert-entity (local.get $entity) (i32.const 192) (i32.const 14))
        (call $item (local.get $entity) (i32.const 48))
        (call $assert (i32.eq (i32.load8_u (i32.const 48)) (i32.const 1)))
        (local.set $handle (i32.load (i32.const 52)))
        (call $assert (i32.eq (call $count (local.get $handle)) (local.get $expected-count)))
        (call $drop (local.get $handle)))
      (func (export "falcon:plugin/plugin@1.2.0#on-enable") (result i32)
        (call $listen (i32.const 13))
        (call $listen (i32.const 42))
        (call $listen (i32.const 135))
        (call $listen (i32.const 136))
        (call $listen (i32.const 23))
        (call $assert (i64.eqz (call $subscribe-custom (i32.const 128) (i32.const 0) (i32.const 2) (i32.const 0))))
        (global.set $first (call $subscribe-custom (i32.const 128) (i32.const 3) (i32.const 2) (i32.const 0)))
        (global.set $second (call $subscribe-custom (i32.const 128) (i32.const 3) (i32.const 2) (i32.const 0)))
        (call $assert (i64.ne (global.get $first) (i64.const 0)))
        (call $assert (i64.ne (global.get $second) (i64.const 0)))
        (call $fire (i32.const 128) (i32.const 1) (i32.const 144) (i32.const 3) (i32.const 1) (i32.const 64))
        (call $assert (i32.eqz (i32.load8_u (i32.const 76))))
        (call $string-is (i32.const 68) (i32.const 144) (i32.const 3))
        (call $fire (i32.const 128) (i32.const 3) (i32.const 144) (i32.const 3) (i32.const 1) (i32.const 64))
        (call $assert (i32.eq (i32.load8_u (i32.const 64)) (i32.const 1)))
        (call $assert (i32.eq (i32.load8_u (i32.const 76)) (i32.const 1)))
        (call $string-is (i32.const 68) (i32.const 160) (i32.const 3))
        (call $fire (i32.const 128) (i32.const 3) (i32.const 144) (i32.const 3) (i32.const 1) (i32.const 64))
        (call $assert (i32.eqz (i32.load8_u (i32.const 76))))
        (call $string-is (i32.const 68) (i32.const 144) (i32.const 3))
        (i32.const 1))
      (func (export "falcon:plugin/plugin@1.2.0#on-event") (param $subscription i64)
        (local $kind i32)
        (local $entity i64)
        (local.set $kind (call $kind))
        (if (i32.eq (local.get $kind) (i32.const 30))
          (then
            (call $assert (i64.eq (local.get $subscription) (global.get $first)))
            (call $name (i32.const 16))
            (call $string-is (i32.const 16) (i32.const 128) (i32.const 3))
            (call $data (i32.const 16))
            (call $string-is (i32.const 16) (i32.const 144) (i32.const 3))
            (call $unsubscribe (global.get $first))
            (call $unsubscribe (global.get $second))
            (call $set-data (i32.const 160) (i32.const 3))
            (call $cancel (i32.const 1))
            (return)))
        (if (i32.eq (local.get $kind) (i32.const 23))
          (then
            (call $assert (i64.eqz (call $id (global.get $spawn))))
            (call $lookup (global.get $spawn) (i32.const 32))
            (call $assert (i32.eqz (i32.load8_u (i32.const 32))))
            (call $assert (i64.eqz (call $id (global.get $ground))))
            (call $lookup (global.get $ground) (i32.const 32))
            (call $assert (i32.eqz (i32.load8_u (i32.const 32))))
            (call $assert-item (global.get $kept) (i32.const 3))
            (return)))
        (call $event-entity (i32.const 0))
        (call $assert (i32.eq (i32.load8_u (i32.const 0)) (i32.const 1)))
        (local.set $entity (i64.load (i32.const 8)))
        (if (i32.eq (local.get $kind) (i32.const 42))
          (then
            (global.set $spawn (local.get $entity))
            (call $assert-entity (local.get $entity) (i32.const 176) (i32.const 13))
            (call $level (local.get $entity) (i32.const 32))
            (call $assert (i32.eq (i32.load8_u (i32.const 32)) (i32.const 1)))
            (call $drop-level (i32.load (i32.const 36)))
            (call $position (local.get $entity) (i32.const 80))
            (call $assert (f64.eq (f64.load (i32.const 80)) (f64.const 2.5))))
          (else
            (global.set $ground (local.get $entity))
            (call $assert-item (local.get $entity) (i32.const 2))
            (if (i32.eq (local.get $kind) (i32.const 136))
              (then
                (call $event-target (i32.const 0))
                (call $assert (i32.eq (i32.load8_u (i32.const 0)) (i32.const 1)))
                (global.set $kept (i64.load (i32.const 8)))
                (call $assert-item (global.get $kept) (i32.const 3))))))
        (call $cancel (i32.const 1)))))";

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writePlugin(const fs::path &root, const char *name, std::string_view wat) {
        const auto directory = root / name;
        fs::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << "{\"name\":\"" << name << "\",\"version\":\"1.0.0\",\"main\":\"events.wasm\",\"runtime\":\"wasm\"}";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(wat.data(), wat.size(), &wasm) == nullptr, "the event module did not assemble");
        std::ofstream(directory / "events.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
    }

    void checkBindingCapacity(WasmPlugin &guest) {
        constexpr size_t limit = 65536;
        constexpr size_t liveSubscriptions = 5;
        for (size_t index = liveSubscriptions + 1; index < limit; ++index)
            guest.addBinding();
        const uint64_t id = guest.subscribeEvent(FALCON_EVENT_SERVER_TICK, FALCON_PRIORITY_NORMAL, false);
        require(id != 0, "a refused or removed subscription consumed a binding");
        require(guest.subscribeEvent(FALCON_EVENT_SERVER_TICK, FALCON_PRIORITY_NORMAL, false) == 0,
                "an event subscription exceeded the binding limit");
        guest.unsubscribeEvent(id);
        const uint64_t replacement = guest.subscribeEvent(FALCON_EVENT_SERVER_TICK, FALCON_PRIORITY_NORMAL, false);
        require(replacement != 0 && replacement != id, "an unsubscribed binding could not be replaced");
        guest.unsubscribeEvent(replacement);
    }

    void run(const fs::path &root) {
        ServerNetworkHandler owner("Wasm events", "", 1);
        Level &level = owner.getLevel();
        level.setOwner(&owner);

        writePlugin(root, "Events", EVENTS);
        writePlugin(root, "NoCallback", NO_CALLBACK);
        PluginManager &plugins = owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        require(plugins.getPlugins().size() == 2, "the event test plugins did not load");
        WasmPlugin *guest = nullptr;
        for (const auto &plugin: plugins.getPlugins()) {
            if (plugin->mDescription.mName == "Events") {
                require(plugin->mEnabled, "custom event text or dispatch failed");
                guest = static_cast<WasmPlugin *>(plugin->mInstance.get());
            } else {
                require(plugin->mEnabled, "the plugin without on-event received a subscription id");
            }
        }
        require(guest != nullptr, "the event test plugin is missing");
        require(!plugins.hasSubscribers(FALCON_EVENT_CUSTOM), "unsubscribed custom listeners are still registered");

        require(plugins.hasSubscribers(FALCON_EVENT_ENTITY_SPAWN), "the spawn callback did not register");
        require(owner.spawnActor(level, "minecraft:pig", Vector3f(2.5f, 64.0f, 2.5f)) == nullptr,
                "the pending pig could not be inspected and cancelled");
        require(!guest->isFaulted(), "the pending pig was unreadable");

        auto &items = owner.getItemEntities();
        items.push_back(std::make_unique<ItemActor>(101, owner.createItemStack("minecraft:stone", 2)));
        items.push_back(std::make_unique<ItemActor>(102, owner.createItemStack("minecraft:stone", 3)));
        NetworkIdentifier connection;
        ServerPlayer player(connection, 100);
        auto &before = owner.getEventBus().before();

        PlayerPickupItemBeforeEvent pickup(player, *items[0], items[0]->getItem());
        before.mPlayerPickupItem.emit(pickup);
        require(pickup.isCancelled(), "the pickup callback could not read the ground item");
        ItemDespawnBeforeEvent despawn(*items[0]);
        before.mItemDespawn.emit(despawn);
        require(despawn.isCancelled(), "the despawn callback could not read the ground item");
        ItemMergeBeforeEvent merge(*items[0], *items[1]);
        before.mItemMerge.emit(merge);
        require(merge.isCancelled(), "the merge callback could not distinguish the two ground items");

        items[0]->setRemoved(true);
        PluginEvent tick;
        tick.mType = FALCON_EVENT_SERVER_TICK;
        plugins.dispatch(tick);
        require(!guest->isFaulted(), "the live and removed entity ids did not resolve as expected after dispatch");
        checkBindingCapacity(*guest);
        plugins.disableAll();
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("falcon-wasm-events-" + std::to_string(stamp));
    int result = 0;
    try {
        fs::create_directories(root);
        ServerPaths::setRoot(root);
        run(root);
        std::cout << "Wasm event checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Wasm event regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    return result;
}

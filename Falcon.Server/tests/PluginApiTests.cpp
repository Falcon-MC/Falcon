#include <falcon/Plugin.hpp>

#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginActor.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginCommand.h"
#include "Falcon/Plugin/PluginDescription.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Falcon/Plugin/WasmHost.h"
#include "Core/Archive/ZipArchive.h"
#include "Core/Event/EventBus.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginContainers.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerOpenPacket.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Structure/McStructure.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ExecuteCommandOrigin.h"
#include "Server/Commands/PlayerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Inventory/VirtualContainer.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/SignBlockActor.h"
#include "World/Level/Block/ObsidianBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "Resources/ResourcePackManager.h"

#include <wasmtime.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

class ServerTickProbe {
public:
    static void removeSimulated(ServerNetworkHandler &owner) {
        owner._removeSimulatedPlayers();
    }

    // what the start of a tick does for the spawns that tick may make
    static void reserveSpawns(ServerNetworkHandler &owner) {
        owner._reserveSimulatedSpawns();
    }

    static void flushPostedTasks(ServerNetworkHandler &owner) {
        std::vector<std::function<void()>> tasks;
        tasks.swap(owner.mMainThreadTasks);
        for (const auto &task: tasks)
            task();
    }

    static EntityDataMap playerMetadata(ServerNetworkHandler &owner, ServerPlayer &player) {
        return owner._buildPlayerData(player);
    }

    static void useItem(ServerNetworkHandler &owner, ServerPlayer &player, bool heldRepeat = false) {
        owner.mCurrentTick += 10;
        owner._useHeldItem(player, heldRepeat);
    }

    static void advanceItemUse(ServerNetworkHandler &owner, ServerPlayer &player, int64_t ticks) {
        owner.mCurrentTick += ticks;
        owner._tickItemUse(player);
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Fixture {
        ServerNetworkHandler owner{"Plugin api", "", 1};
        Level *level = nullptr;
        ServerPlayer *player = nullptr;

        Fixture() {
            level = &owner.getWorlds().getDefault().getOverworld();
            // the world is never opened here: give the level the server open() would, so its actors reach the bus
            level->setOwner(&owner);
            level->setSpawnPosition(Vector3i(500, 64, 500));
            level->insertChunk(LevelChunk(0, 0));
            NetworkIdentifier id;
            player = &owner.getPlayers().try_emplace(id, id, 7001).first->second;
            player->setName("Tester");
            player->getAttributes() = ActorAttributes::createPlayerDefaults();
            player->moveToLevel(*level);
            player->setLoginState(ServerPlayer::LoginState::Spawned);
            player->setPosition(Vector3f(2.5f, 100.0f, 2.5f));
            player->getInventoryManager().attach(player, &owner);
        }

        FalconPlayer *playerHandle() const {
            return reinterpret_cast<FalconPlayer *>(player);
        }

        FalconLevel *levelHandle() const {
            return reinterpret_cast<FalconLevel *>(level);
        }
    };

    void customBlockStates(const FalconServerApi &api, Fixture &fixture) {
        CustomBlockDefinition lamp;
        lamp.mIdentifier = "test:lamp";
        lamp.mStates.push_back({"test:level", {Tag::ofInt(0), Tag::ofInt(1)}});
        lamp.mStates.push_back({"test:side", {Tag::ofString("left"), Tag::ofString("right")}});
        require(CustomContentRegistry::getInstance().registerBlock(lamp, fixture.owner.getItemDefinitions(),
                                                                   fixture.owner.getBlockDefinitions()) != nullptr,
                "the pack block was not registered");
        const FalconBlockPos position{6, 101, 6};
        require(api.levelSetBlock(fixture.levelHandle(), position, "test:lamp", R"({"test:level":1})") == 1,
                "a pack block was refused with one of its states");
        require(std::string(api.levelGetBlockStates(fixture.levelHandle(), position))
                        == R"({"test:level":1,"test:side":"left"})",
                "a pack block was placed in another state");
        require(api.levelSetBlock(fixture.levelHandle(), position, "test:lamp", R"({"test:side":"up"})") == 0,
                "a pack block took a value only its other state could have");
        require(api.levelSetBlock(fixture.levelHandle(), position, "test:lamp", R"({"test:level":2})") == 0,
                "a pack block took a value it does not declare");
        require(api.levelSetBlock(fixture.levelHandle(), position, "minecraft:air", nullptr) == 1,
                "the pack block was not removed");
    }

    void customBlockFriction(const FalconServerApi &api) {
        LoadedPlugin plugin;
        plugin.mDescription.mName = "BlockFriction";
        plugin.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(plugin);
        const auto check = [&](const char *name, float friction, const std::string &components, float expected) {
            FalconCustomBlockDescriptorV2 descriptor{};
            descriptor.block.identifier = name;
            descriptor.block.friction = friction;
            descriptor.block.displayName = "";
            descriptor.components = components.data();
            descriptor.componentsSize = (uint32_t) components.size();
            require(api.registerCustomBlockWithComponents(handle, &descriptor) == 1, "custom floor rejected");
            const auto &property = CustomContentRegistry::getInstance().getBlockProperties().back();
            const auto *wire = property.mProperties.get("components");
            const auto *value = wire == nullptr ? nullptr : wire->get("minecraft:friction");
            require(property.mName == name && value != nullptr && value->getFloat("value", -1.0f) == expected,
                    "incorrect custom floor friction sent to the client");
            require(wire->get("minecraft:display_name") == nullptr, "empty block name hid the pack translation");
        };
        check("test:default_floor", 0.6f, "", 0.4f);
        check("test:custom_floor", 0.2f, "", 0.2f);
        check("test:explicit_floor", 0.6f, R"({"minecraft:friction":0.6})", 0.6f);
        check("test:zero_floor", 0.6f, R"({"minecraft:friction":{"value":0}})", 0.0f);
    }

    void customItems(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin plugin;
        plugin.mDescription.mName = "CustomItems";
        plugin.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(plugin);
        FalconCustomItemDescriptor legacy{};
        legacy.identifier = "test:legacy";
        legacy.maxStackSize = 12;
        legacy.maxDurability = 31;
        int uses = 0;
        legacy.userData = &uses;
        legacy.onUse = [](FalconPlayer *, FalconItem *, void *data) {
            ++*static_cast<int *>(data);
            return 1;
        };
        require(api.registerCustomItem(handle, &legacy) == 1, "legacy descriptor was rejected");
        require(CustomContentRegistry::getInstance().findItem(legacy.identifier)->mMaxStackSize == 12,
                "legacy descriptor defaults changed");
        const auto definition = fixture.owner.getItemDefinitions().getDefinition(legacy.identifier);
        const Tag *componentsOnWire = definition->getComponentData().get("components");
        require(componentsOnWire && !componentsOnWire->get("minecraft:display_name"),
                "an omitted item name hid the pack translation");
        FalconItemInfo legacyInfo{};
        require(api.serverItemInfo(legacy.identifier, &legacyInfo) == 1 && legacyInfo.maxStackSize == 12
                        && legacyInfo.maxDurability == 31,
                "the custom item type has no info");
        FalconItem *legacyStack = api.itemCreate(legacy.identifier, 1);
        require(api.itemMaxStackSize(legacyStack) == 12 && api.itemMaxDurability(legacyStack) == 31,
                "the custom item instance did not use its descriptor limits");
        api.itemDestroy(legacyStack);
        fixture.player->getInventory().setItemInHand(fixture.owner.createItemStack(legacy.identifier, 1));
        ServerTickProbe::useItem(fixture.owner, *fixture.player);
        ServerTickProbe::useItem(fixture.owner, *fixture.player, true);
        ServerTickProbe::useItem(fixture.owner, *fixture.player, true);
        require(uses == 1, "holding a custom item repeated its use");
        ServerTickProbe::useItem(fixture.owner, *fixture.player);
        require(uses == 2, "the next press did not use the custom item");

        fixture.player->setLastChunkPosition(0, 0);
        PlayerAuthInputPacket input;
        input.mPosition = fixture.player->getEyePosition();
        input.mInputData = {(int32_t) PlayerAuthInputData::StartUsingItem};
        input.mHasItemUseTransaction = true;
        input.mItemUseTransaction.mActionType = 1;
        const auto sendUse = [&](ItemUseTriggerType trigger) {
            ++input.mTick;
            input.mItemUseTransaction.mTriggerType = trigger;
            MovementHandler::handlePlayerAuthInput(fixture.owner, fixture.player->getNetworkIdentifier(),
                                                   *fixture.player, input);
        };
        sendUse(ItemUseTriggerType::SimulationTick);
        input.mInputData.clear();
        input.mPlayerActions.emplace_back().mAction = PlayerActionType::StartUsingItem;
        sendUse(ItemUseTriggerType::SimulationTick);
        require(uses == 2, "a start flag or action turned a held transaction into another custom use");
        sendUse(ItemUseTriggerType::PlayerInput);
        require(uses == 3, "the next actual press was swallowed after a held use");

        FalconCustomItemDescriptorV2 snack{};
        snack.item.identifier = "test:snack";
        snack.item.displayName = "Snack";
        snack.item.maxStackSize = 16;
        snack.item.maxDurability = 20;
        snack.components = "[]";
        snack.componentsSize = 2;
        require(api.registerCustomItemWithComponents(handle, &snack) == 0, "a non-object was accepted");
        snack.components = "{";
        snack.componentsSize = 1;
        require(api.registerCustomItemWithComponents(handle, &snack) == 0, "malformed components were accepted");
        snack.componentsSize = FALCON_CUSTOM_ITEM_COMPONENTS_MAX_BYTES + 1;
        require(api.registerCustomItemWithComponents(handle, &snack) == 0, "oversized component bytes were accepted");
        require(CustomContentRegistry::getInstance().findItem(snack.item.identifier) == nullptr,
                "a rejected registration reserved the identifier");

        constexpr char components[] = R"({
            "minecraft:food": {"nutrition": 4, "saturation_modifier": 0.5},
            "minecraft:use_modifiers": {"use_duration": 1.0},
            "minecraft:use_animation": "eat",
            "minecraft:max_stack_size": 8,
            "minecraft:cooldown": {"category": "test:snack", "duration": 1.25},
            "minecraft:durability": {"max_durability": 37}
        })";
        snack.components = components;
        snack.componentsSize = sizeof(components) - 1;
        require(api.registerCustomItemWithComponents(handle, &snack) == 1, "the component descriptor was rejected");
        const ItemStack stack = fixture.owner.createItemStack(snack.item.identifier, 2);
        require(!stack.isAir(), "the component item is unavailable in the inventory");
        const Tag *wireComponents = stack.mDefinition->getComponentData().get("components");
        const Tag *label = wireComponents == nullptr ? nullptr : wireComponents->get("minecraft:display_name");
        require(label && label->getString("value", "") == "Snack", "explicit item name was lost");
        const Tag *food = wireComponents == nullptr ? nullptr : wireComponents->get("minecraft:food");
        require(food != nullptr && food->getInt("nutrition", 0) == 4, "food was omitted from the client definition");
        require(ServerNetworkHandler::useDurationTicksFor(stack) == 20, "use duration did not come from the component");
        require(CustomContentRegistry::getInstance().findItem(snack.item.identifier)->mMaxStackSize == 8,
                "the explicit stack-size component did not override the descriptor");
        FalconItem *snackStack = api.itemCreate(snack.item.identifier, 2);
        api.itemSetDamage(snackStack, 5);
        require(api.itemMaxStackSize(snackStack) == 8 && api.itemMaxDurability(snackStack) == 37,
                "the item instance did not report the component overrides");
        api.itemDestroy(snackStack);

        ServerPlayer &player = *fixture.player;
        const Tag *cooldown = wireComponents->get("minecraft:cooldown");
        require(cooldown != nullptr && cooldown->getString("category") == "test:snack"
                        && cooldown->getFloat("duration") == 1.25f && cooldown->getString("type") == "use",
                "the client did not receive the cooldown component");
        player.getInventory().setItemInHand(stack);
        player.setFood(20.0f);
        ServerTickProbe::useItem(fixture.owner, player);
        require(!player.getFlags().get(ActorFlag::UsingItem), "the snack could be eaten at full hunger");
        player.setFood(12.0f);
        player.setSaturation(0.0f);
        ServerTickProbe::useItem(fixture.owner, player);
        require(player.getFlags().get(ActorFlag::UsingItem), "the snack did not enter the normal use path");
        ServerTickProbe::advanceItemUse(fixture.owner, player, 19);
        require(player.getFood() == 12.0f && player.getInventory().getItemInHand().mCount == 2,
                "the snack was consumed before its use duration");
        // the server leaves the client five ticks to report the end itself
        ServerTickProbe::advanceItemUse(fixture.owner, player, 6);
        require(player.getFood() == 16.0f && player.getSaturation() == 4.0f
                        && player.getInventory().getItemInHand().mCount == 1,
                "the snack did not apply its food component and consume one item");
        player.startItemCooldown(stack, 100);
        require(player.getItemCooldownRemaining(stack, 100) == 25, "custom cooldown duration ignored");
        player.startItemCooldown(stack, 100, 8);
        require(player.getCooldownRemaining("test:snack", 100) == 8, "explicit cooldown duration ignored");
        player.getInventory().clear();
    }

    void wasmCustomItems() {
        constexpr char module[] = R"((module
          (import "falcon:plugin/content@1.0.6" "register-custom-item-with-components"
            (func $register (param i32) (result i32)))
          (import "falcon:plugin/items@1.1.5" "item-create" (func $create (param i32 i32 i32 i32)))
          (import "falcon:plugin/items@1.1.5" "item-max-stack-size" (func $stack-size (param i32) (result i32)))
          (import "falcon:plugin/items@1.1.5" "item-max-durability" (func $durability (param i32) (result i32)))
          (import "falcon:plugin/types@1.1.5" "[resource-drop]item" (func $drop (param i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "test:wasm_item")
          (data (i32.const 160)
            "{\22minecraft:food\22:{\22nutrition\22:3},\22minecraft:max_stack_size\22:8,"
            "\22minecraft:durability\22:{\22max_durability\22:37}}")
          (func (export "falcon:plugin/plugin@1.0.6#on-enable") (result i32)
            (local $item i32)
            (local $matches i32)
            (i32.store (i32.const 0) (i32.const 128))
            (i32.store (i32.const 4) (i32.const 14))
            (i32.store (i32.const 60) (i32.const 160))
            (i32.store (i32.const 64) (i32.const 108))
            (if (i32.eqz (call $register (i32.const 0))) (then (return (i32.const 0))))
            (call $create (i32.const 128) (i32.const 14) (i32.const 1) (i32.const 96))
            (if (i32.eqz (i32.load8_u (i32.const 96))) (then (return (i32.const 0))))
            (local.set $item (i32.load (i32.const 100)))
            (local.set $matches (i32.and
              (i32.eq (call $stack-size (local.get $item)) (i32.const 8))
              (i32.eq (call $durability (local.get $item)) (i32.const 37))))
            (call $drop (local.get $item))
            (local.get $matches)))
        )";
        LoadedPlugin plugin;
        plugin.mDescription.mName = "WasmItems";
        plugin.mDescription.mVersion = "1.0.0";
        plugin.mDescription.mMain = "items.wasm";
        const auto directory = ServerPaths::getRoot() / "plugins" / "WasmItems";
        plugin.mDirectory = directory.string();
        plugin.mDataFolder = (directory / "data").string();
        std::filesystem::create_directories(plugin.mDataFolder);

        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the item module did not assemble");
        std::ofstream(directory / plugin.mDescription.mMain, std::ios::binary)
                .write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
        require(WasmHost::load(plugin), "the item module did not load");
        require(plugin.mCallbacks.onEnable(plugin.mCallbacks.userData) == 1, "the Wasm custom item checks failed");
        const auto *item = CustomContentRegistry::getInstance().findItem("test:wasm_item");
        require(item != nullptr && item->mIsFood && item->mNutrition == 3, "the Wasm food payload was not registered");
    }

    void effects(const FalconServerApi &api, Fixture &fixture) {
        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        require(api.entityAddEffect(body, FALCON_EFFECT_SPEED, 200, 1, 1) == 1, "speed was not added");
        require(api.entityAddEffect(body, FALCON_EFFECT_SPEED, 100, 0, 1) == 0,
                "a weaker speed replaced a stronger one");
        require(api.entityAddEffect(body, 255, 100, 0, 1) == 0, "an unknown effect id was accepted");
        require(api.entityAddEffect(body, FALCON_EFFECT_HASTE, 0, 0, 1) == 0, "a zero duration was accepted");
        require(api.entityAddEffect(body, FALCON_EFFECT_HASTE, 100, 256, 1) == 0, "amplifier 256 was accepted");
        require(api.entityAddEffect(body, FALCON_EFFECT_NIGHT_VISION, FALCON_EFFECT_INFINITE, 0, 0) == 1,
                "an endless effect was refused");

        FalconEffect effect{};
        require(api.entityEffect(body, FALCON_EFFECT_SPEED, &effect) == 1, "speed is not readable");
        require(effect.type == FALCON_EFFECT_SPEED && effect.amplifier == 1 && effect.duration == 200
                        && effect.showParticles == 1,
                "speed came back as " + std::to_string(effect.amplifier) + "/" + std::to_string(effect.duration));
        require(api.entityEffect(body, FALCON_EFFECT_NIGHT_VISION, &effect) == 1
                        && effect.duration == FALCON_EFFECT_INFINITE && effect.showParticles == 0,
                "night vision is not endless");

        require(api.entityEffectCount(body) == 2, "two effects run");
        require(api.entityEffectAt(body, 0, &effect) == 1 && effect.type == FALCON_EFFECT_SPEED,
                "effects are listed by id");
        require(api.entityEffectAt(body, 2, &effect) == 0, "an index past the end found an effect");

        require(api.entityRemoveEffect(body, FALCON_EFFECT_SPEED) == 1, "speed was not removed");
        require(api.entityRemoveEffect(body, FALCON_EFFECT_SPEED) == 0, "a missing effect was removed");
        api.entityClearEffects(body);
        require(api.entityEffectCount(body) == 0, "clearing left effects");
    }

    void attributes(const FalconServerApi &api, Fixture &fixture) {
        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        const uint32_t count = api.entityAttributeCount(body);
        require(count == fixture.player->getAttributes().getAll().size(), "the attribute count differs");
        require(api.entityAttributeName(body, count) == nullptr, "an index past the end has a name");

        bool listed = false;
        for (uint32_t index = 0; index < count; ++index)
            listed = listed || std::string(api.entityAttributeName(body, index)) == "minecraft:movement";
        require(listed, "movement is not listed");

        FalconAttribute attribute{};
        require(api.entityAttribute(body, "minecraft:movement", &attribute) == 1, "movement is not readable");
        require(std::fabs(attribute.value - 0.1f) < 1e-6f && attribute.defaultValue == attribute.value,
                "movement starts at " + std::to_string(attribute.value));
        require(api.entityAttribute(body, "minecraft:nothing", &attribute) == 0, "an unknown attribute was found");

        require(api.entitySetAttribute(body, "minecraft:movement", 0.2f) == 1, "movement was not set");
        require(std::fabs(fixture.player->getAttributes().get("minecraft:movement") - 0.2f) < 1e-6f,
                "the new movement did not reach the player");
        require(api.entitySetAttribute(body, "minecraft:knockback_resistance", 5.0f) == 0,
                "a value above the maximum was accepted");
        require(api.entitySetAttribute(body, "minecraft:movement", std::nanf("")) == 0, "nan was accepted");
        require(api.entitySetAttribute(body, "minecraft:nothing", 1.0f) == 0, "an unknown attribute was set");
        FalconAttribute previousHealth{};
        require(api.entityAttribute(body, "minecraft:health", &previousHealth) == 1, "health was not reported");
        require(api.entitySetMaxHealth(body, 22) == 1, "maximum health was not set");
        FalconAttribute health{};
        require(api.entityAttribute(body, "minecraft:health", &health) == 1 && health.maximum == 22.0f,
                "increased maximum health was not reported");
        require(api.entitySetMaxHealth(body, 10) == 1, "maximum health was not lowered");
        require(api.entityAttribute(body, "minecraft:health", &health) == 1 && health.maximum == 10.0f &&
                        health.value <= 10.0f,
                "current health was not clamped after lowering the maximum");
        require(api.entitySetMaxHealth(body, std::nanf("")) == 0, "nan maximum health was accepted");
        require(api.entitySetMaxHealth(body, previousHealth.maximum) == 1, "maximum health was not restored");
        require(api.entitySetAttribute(body, "minecraft:health", previousHealth.value) == 1, "health was not restored");
    }

    // nobody listens on the fixture's connection: these only have to reach the send path without failing
    void playerReadings(const FalconServerApi &api, Fixture &fixture) {
        FalconPlayer *handle = fixture.playerHandle();
        ServerPlayer &player = *fixture.player;
        const int32_t limit = fixture.level->getViewDistance();
        ChunkStreamState &stream = player.getChunkStreamState();
        const int32_t previousRadius = stream.mRadius;
        const float previousSaturation = player.getSaturation();
        const float previousExhaustion = player.getExhaustion();

        stream.mRadius = 0;
        require(api.playerViewDistance(handle) == limit, "view distance without a client radius differs from the level");
        stream.mRadius = limit + 1;
        require(api.playerViewDistance(handle) == limit, "view distance exceeds the level limit");
        stream.mRadius = 1;
        require(api.playerViewDistance(handle) == 1, "view distance ignores the granted radius");

        player.setSaturation(3.5f);
        player.setExhaustion(2.25f);
        require(api.playerSaturation(handle) == 3.5f, "the current saturation was not returned");
        require(api.playerExhaustion(handle) == 2.25f, "the current exhaustion was not returned");
        require(api.playerViewDistance(nullptr) == 0 && api.playerSaturation(nullptr) == 0.0f
                        && api.playerExhaustion(nullptr) == 0.0f,
                "player readings did not return zero for a missing handle");

        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.1.5" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/players@1.1.5" "player-view-distance" (func $view (param i64) (result i32)))
          (import "falcon:plugin/players@1.1.5" "player-saturation" (func $saturation (param i64) (result f32)))
          (import "falcon:plugin/players@1.1.5" "player-exhaustion" (func $exhaustion (param i64) (result f32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester")
          (func (export "falcon:plugin/plugin@1.1.5#on-enable") (result i32)
            (local $player i64)
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (local.set $player (i64.load (i32.const 8)))
            (if (i32.ne (call $view (local.get $player)) (i32.const 1)) (then (return (i32.const 0))))
            (if (f32.ne (call $saturation (local.get $player)) (f32.const 3.5)) (then (return (i32.const 0))))
            (if (f32.ne (call $exhaustion (local.get $player)) (f32.const 2.25)) (then (return (i32.const 0))))
            (if (call $view (i64.const 0)) (then (return (i32.const 0))))
            (if (f32.ne (call $saturation (i64.const 0)) (f32.const 0)) (then (return (i32.const 0))))
            (f32.eq (call $exhaustion (i64.const 0)) (f32.const 0)))))";
        LoadedPlugin plugin;
        plugin.mDescription.mName = "WasmPlayerReadings";
        plugin.mDescription.mVersion = "1.0.0";
        plugin.mDescription.mMain = "player-readings.wasm";
        const auto directory = ServerPaths::getRoot() / "plugins" / "WasmPlayerReadings";
        plugin.mDirectory = directory.string();
        plugin.mDataFolder = (directory / "data").string();
        std::filesystem::create_directories(plugin.mDataFolder);

        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the player readings module did not assemble");
        std::ofstream(directory / plugin.mDescription.mMain, std::ios::binary)
                .write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
        require(WasmHost::load(plugin), "the player readings imports did not link");
        const PluginApiGuard::CallScope scope(&plugin);
        require(plugin.mCallbacks.onEnable(plugin.mCallbacks.userData) == 1, "Wasm returned different player readings");
        PluginServerApi::releasePlugin(plugin);

        stream.mRadius = previousRadius;
        player.setSaturation(previousSaturation);
        player.setExhaustion(previousExhaustion);
    }

    void soundsAndParticles(const FalconServerApi &api, Fixture &fixture) {
        const FalconVec3 at{2.5, 100.0, 2.5};
        api.playerPlaySound(fixture.playerHandle(), "random.levelup", at, 1.0f, 1.0f);
        api.playerPlaySound(fixture.playerHandle(), nullptr, at, 1.0f, 1.0f);
        api.levelPlaySound(fixture.levelHandle(), "mob.wolf.bark", at, 1.0f, 1.2f);
        api.playerStopSound(fixture.playerHandle(), "random.levelup");
        api.playerStopSound(fixture.playerHandle(), nullptr);
        api.playerSpawnParticle(fixture.playerHandle(), "minecraft:heart_particle", at);
        api.levelSpawnParticle(fixture.levelHandle(), "minecraft:heart_particle", at);
        api.levelSpawnParticle(fixture.levelHandle(), "", at);
    }

    void scoreboard(const FalconServerApi &api, Fixture &fixture) {
        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        require(api.scoreboardAddObjective("kills", "Kills") == 1, "the objective was not added");
        require(api.scoreboardAddObjective("kills", "Again") == 0, "a taken name was added twice");
        require(api.scoreboardObjectiveCount() == 1 && std::string(api.scoreboardObjectiveName(0)) == "kills",
                "the objective is not listed");
        require(std::string(api.scoreboardObjectiveDisplayName("kills")) == "Kills", "the display name was lost");

        int32_t score = 0;
        require(api.scoreboardEntityScore("kills", body, &score) == 0, "a new participant has a score");
        require(api.scoreboardSetEntityScore("kills", body, 3) == 1, "the player score was not set");
        require(api.scoreboardSetEntityScore("missing", body, 3) == 0, "a missing objective took a score");
        require(api.scoreboardEntityScore("kills", body, &score) == 1 && score == 3, "the player score is not 3");
        require(api.scoreboardSetFakePlayerScore("kills", "Herobrine", 99) == 1, "the fake score was not set");
        require(api.scoreboardFakePlayerScore("kills", "Herobrine", &score) == 1 && score == 99,
                "the fake score is not 99");

        require(api.scoreboardScoreCount("kills") == 2, "two participants have scores");
        require(std::string(api.scoreboardScoreAt("kills", 0, &score)) == "Tester" && score == 3,
                "the first score is not the player's");
        require(api.scoreboardScoreEntity("kills", 0) == body, "the first score does not lead to the player");
        require(std::string(api.scoreboardScoreAt("kills", 1, &score)) == "Herobrine" && score == 99,
                "the second score is not the fake player's");
        require(api.scoreboardScoreEntity("kills", 1) == nullptr, "a fake player has an entity");

        require(api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_SIDEBAR, "kills", 0) == 1, "the sidebar was not set");
        require(std::string(api.scoreboardDisplayObjective(FALCON_DISPLAY_SLOT_SIDEBAR)) == "kills",
                "the sidebar does not show the objective");
        require(api.scoreboardSetDisplay(7, "kills", 0) == 0, "an unknown slot was accepted");
        require(api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_SIDEBAR, nullptr, 0) == 1
                        && api.scoreboardDisplayObjective(FALCON_DISPLAY_SLOT_SIDEBAR) == nullptr,
                "the sidebar was not cleared");

        require(api.scoreboardResetFakePlayerScore("kills", "Herobrine") == 1, "the fake score was not reset");
        require(api.scoreboardFakePlayerScore("kills", "Herobrine", &score) == 0, "a reset score is still there");
        require(api.scoreboardResetEntityScore("kills", body) == 1, "the player score was not reset");
        require(api.scoreboardRemoveObjective("kills") == 1 && api.scoreboardObjectiveCount() == 0,
                "the objective was not removed");
    }

    void wasmPersonalScoreboard(Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.1.4" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/players@1.1.4" "player-send-scoreboard"
            (func $show (param i64 i32 i32 i32 i32) (result i32)))
          (import "falcon:plugin/players@1.1.4" "player-remove-scoreboard" (func $remove (param i64) (result i32)))
          (import "falcon:plugin/players@1.1.4" "player-has-scoreboard" (func $has (param i64) (result i32)))
          (import "falcon:plugin/players@1.1.4" "player-set-scoreboard-line"
            (func $set (param i64 i32 i32 i32) (result i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester\00x")
          (data (i32.const 144) "Stats\00x")
          (data (i32.const 160) "\c3\a9")
          (func (export "falcon:plugin/plugin@1.1.4#on-enable") (result i32)
            (local $viewer i64)
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (local.set $viewer (i64.load (i32.const 8)))
            (if (call $has (local.get $viewer)) (then (return (i32.const 0))))
            (if (call $set (local.get $viewer) (i32.const 0) (i32.const 160) (i32.const 2))
              (then (return (i32.const 0))))
            ;; longer slices include the embedded NUL in the line, then the title
            (i32.store (i32.const 16) (i32.const 128))
            (i32.store (i32.const 20) (i32.const 8))
            (if (call $show (local.get $viewer) (i32.const 144) (i32.const 5) (i32.const 16) (i32.const 1))
              (then (return (i32.const 0))))
            (i32.store (i32.const 20) (i32.const 6))
            (if (call $show (local.get $viewer) (i32.const 144) (i32.const 7) (i32.const 16) (i32.const 1))
              (then (return (i32.const 0))))
            (if (call $has (local.get $viewer)) (then (return (i32.const 0))))
            (if (i32.eqz (call $show (local.get $viewer) (i32.const 144) (i32.const 5) (i32.const 16) (i32.const 1)))
              (then (return (i32.const 0))))
            (if (i32.eqz (call $has (local.get $viewer))) (then (return (i32.const 0))))
            (if (call $set (local.get $viewer) (i32.const 1) (i32.const 160) (i32.const 2))
              (then (return (i32.const 0))))
            (if (call $set (local.get $viewer) (i32.const 0) (i32.const 128) (i32.const 8))
              (then (return (i32.const 0))))
            ;; a two-byte character followed by 1023 ASCII bytes exceeds the byte limit by one
            (memory.fill (i32.const 162) (i32.const 97) (i32.const 1023))
            (if (call $set (local.get $viewer) (i32.const 0) (i32.const 160) (i32.const 1025))
              (then (return (i32.const 0))))
            (if (i32.eqz (call $set (local.get $viewer) (i32.const 0) (i32.const 160) (i32.const 1024)))
              (then (return (i32.const 0))))
            (if (i32.eqz (call $remove (local.get $viewer))) (then (return (i32.const 0))))
            (if (call $has (local.get $viewer)) (then (return (i32.const 0))))
            (if (call $set (local.get $viewer) (i32.const 0) (i32.const 160) (i32.const 2))
              (then (return (i32.const 0))))
            (call $show (local.get $viewer) (i32.const 144) (i32.const 5) (i32.const 16) (i32.const 1)))))";
        LoadedPlugin plugin;
        plugin.mDescription.mName = "WasmScoreboard";
        plugin.mDescription.mVersion = "1.0.0";
        plugin.mDescription.mMain = "scoreboard.wasm";
        const auto directory = ServerPaths::getRoot() / "plugins" / "WasmScoreboard";
        plugin.mDirectory = directory.string();
        plugin.mDataFolder = (directory / "data").string();
        std::filesystem::create_directories(plugin.mDataFolder);

        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the scoreboard module did not assemble");
        std::ofstream(directory / plugin.mDescription.mMain, std::ios::binary)
                .write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
        require(WasmHost::load(plugin), "the 1.1.4 scoreboard imports did not link");
        LoadedPlugin other;
        {
            const PluginApiGuard::CallScope otherScope(&other);
            const char *lines[] = {"Original"};
            require(PluginServerApi::get().playerSendScoreboard(fixture.playerHandle(), "Other", lines, 1) == 1,
                    "the other plugin could not show its sidebar");
        }
        const PluginApiGuard::CallScope scope(&plugin);
        require(plugin.mCallbacks.onEnable(plugin.mCallbacks.userData) == 1, "Wasm failed the personal sidebar checks");
        require(fixture.player->getPersonalScoreboard().ownedBy(&plugin), "Wasm did not take over the sidebar");
        PluginServerApi::releasePlugin(plugin);
        require(!fixture.player->getPersonalScoreboard().active(), "Wasm left its sidebar behind");
    }

    void containers(const FalconServerApi &api, Fixture &fixture) {
        const Vector3i chestAt(4, 100, 4);
        fixture.level->setBlock(chestAt, VanillaBlocks::fromIdentifier("minecraft:chest")->toBlockState(), false);
        fixture.level->getBlockActors().getOrCreate<ChestBlockActor>(chestAt);
        const FalconBlockPos chest{4, 100, 4};
        const FalconBlockPos nothing{6, 100, 6};

        require(api.levelContainerSize(fixture.levelHandle(), chest) == 27, "a chest does not have 27 slots");
        require(api.levelContainerSize(fixture.levelHandle(), nothing) == 0, "an empty spot has slots");
        FalconItem *diamonds = api.itemCreate("minecraft:diamond", 3);
        require(diamonds != nullptr, "no diamond item");
        require(api.itemCreate("minecraft:air", 1) == nullptr, "air made an item");
        require(api.levelSetContainerItem(fixture.levelHandle(), chest, 5, diamonds) == 1, "the chest took nothing");
        require(api.levelSetContainerItem(fixture.levelHandle(), chest, 27, diamonds) == 0, "slot 27 was written");
        require(api.levelSetContainerItem(fixture.levelHandle(), nothing, 0, diamonds) == 0, "air took an item");

        FalconItem *stored = api.levelContainerItem(fixture.levelHandle(), chest, 5);
        require(stored != nullptr && std::string(api.itemIdentifier(stored)) == "minecraft:diamond"
                        && api.itemCount(stored) == 3,
                "the chest does not hold the diamonds");
        api.itemDestroy(stored);
        FalconItem *empty = api.levelContainerItem(fixture.levelHandle(), chest, 6);
        require(empty != nullptr && api.itemIsEmpty(empty) != 0, "an untouched slot is not empty");
        api.itemDestroy(empty);
        require(api.levelSetContainerItem(fixture.levelHandle(), chest, 5, nullptr) == 1, "the slot was not cleared");
        stored = api.levelContainerItem(fixture.levelHandle(), chest, 5);
        require(api.itemIsEmpty(stored) != 0, "a cleared slot kept its item");
        api.itemDestroy(stored);

        require(api.playerEnderChestSize(fixture.playerHandle()) == 27, "the ender chest does not have 27 slots");
        require(api.playerSetEnderChestItem(fixture.playerHandle(), 0, diamonds) == 1, "the ender chest took nothing");
        stored = api.playerEnderChestItem(fixture.playerHandle(), 0);
        require(api.itemCount(stored) == 3, "the ender chest does not hold the diamonds");
        api.itemDestroy(stored);
        require(api.playerEnderChestItem(fixture.playerHandle(), 27) == nullptr, "ender chest slot 27 exists");
        api.itemDestroy(diamonds);

        const Vector3i signAt(8, 100, 8);
        const Block *standingSign = VanillaBlocks::fromIdentifier("minecraft:standing_sign");
        fixture.level->setBlock(signAt, standingSign->toBlockState(), false);
        fixture.level->getBlockActors().getOrCreate<SignBlockActor>(signAt);
        const FalconBlockPos sign{8, 100, 8};
        require(api.levelSignText(fixture.levelHandle(), nothing, FALCON_SIGN_FRONT) == nullptr, "air has text");
        require(std::string(api.levelSignText(fixture.levelHandle(), sign, FALCON_SIGN_FRONT)).empty(),
                "a new sign has text");
        require(api.levelSetSignText(fixture.levelHandle(), sign, FALCON_SIGN_BACK, "Hello") == 1,
                "the sign was not written");
        require(std::string(api.levelSignText(fixture.levelHandle(), sign, FALCON_SIGN_BACK)) == "Hello",
                "the back of the sign does not read Hello");
        require(std::string(api.levelSignText(fixture.levelHandle(), sign, FALCON_SIGN_FRONT)).empty(),
                "writing the back changed the front");
        require(api.levelSetSignText(fixture.levelHandle(), sign, 2, "Hello") == 0, "an unknown side was written");
    }

    void persistentData(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin first;
        first.mDescription.mName = "First";
        LoadedPlugin second;
        second.mDescription.mName = "Second";
        FalconPlugin *one = PluginManager::toHandle(first);
        FalconPlugin *two = PluginManager::toHandle(second);

        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        require(api.entityData(one, body, "rank") == nullptr, "a new player has data");
        require(api.entitySetData(one, body, "rank", "builder") == 1, "the player data was not set");
        require(api.entitySetData(two, body, "rank", "guest") == 1, "the second plugin could not set its key");
        require(std::string(api.entityData(one, body, "rank")) == "builder", "a plugin read another's value");
        require(std::string(api.entityData(two, body, "rank")) == "guest", "the second value was lost");
        require(api.entitySetData(one, body, "", "x") == 0, "an empty key was accepted");
        require(api.entityDataCount(one, body) == 1 && std::string(api.entityDataKey(one, body, 0)) == "rank",
                "the keys are not listed per plugin");

        const Tag saved = fixture.player->saveNbt("world");
        NetworkIdentifier id;
        ServerPlayer loaded(id, 7002);
        loaded.loadNbt(saved, fixture.owner.getCodecContext());
        const auto stored = loaded.getDynamicProperties().find("First:rank");
        require(stored != loaded.getDynamicProperties().end() && stored->second.mString == "builder",
                "the player data did not survive the save");

        require(api.entitySetData(one, body, "rank", nullptr) == 1 && api.entityData(one, body, "rank") == nullptr,
                "the player data was not removed");

        FalconItem *sword = api.itemCreate("minecraft:diamond_sword", 1);
        require(api.itemSetData(one, sword, "owner", "Tester") == 1, "the item data was not set");
        require(std::string(api.itemData(one, sword, "owner")) == "Tester", "the item data is not readable");
        require(api.itemData(two, sword, "owner") == nullptr, "a plugin read another's item value");
        FalconItem *copy = api.itemCopy(sword);
        require(std::string(api.itemData(one, copy, "owner")) == "Tester", "a copy lost the item data");

        uint32_t length = 0;
        const uint8_t *nbt = api.itemNbt(sword, &length);
        require(nbt != nullptr && length > 0, "an item with data has no tag");
        const std::vector<uint8_t> bytes(nbt, nbt + length);
        FalconItem *plain = api.itemCreate("minecraft:diamond_sword", 1);
        require(api.itemSetNbt(plain, bytes.data(), (uint32_t) bytes.size()) == 1, "the tag was not written");
        require(std::string(api.itemData(one, plain, "owner")) == "Tester", "the written tag lost the data");
        const uint8_t garbage[3] = {0xff, 0x01, 0x02};
        require(api.itemSetNbt(plain, garbage, 3) == 0, "garbage was taken as a tag");
        require(api.itemSetNbt(plain, nullptr, 0) == 1 && api.itemData(one, plain, "owner") == nullptr,
                "an empty tag did not clear the item");

        require(api.itemSetData(one, sword, "owner", nullptr) == 1 && api.itemData(one, sword, "owner") == nullptr,
                "the item data was not removed");
        api.itemDestroy(plain);
        api.itemDestroy(copy);
        api.itemDestroy(sword);

        require(api.entityNbt(body, &length) != nullptr && length > 0, "the player has no saved state");
        require(api.entitySetNbt(body, garbage, 3) == 0, "a player was loaded from a tag");
    }

    struct CommandProbe {
        int calls = 0;
        std::vector<std::string> arguments;
        bool player = false;
    };

    int probeHandler(FalconCommandSender *sender, const char *const *arguments, uint32_t count, void *userData) {
        auto &probe = *static_cast<CommandProbe *>(userData);
        probe.calls++;
        probe.arguments.assign(arguments, arguments + count);
        probe.player = PluginServerApi::get().senderPlayer(sender) != nullptr;
        return 1;
    }

    void commands(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin owned;
        owned.mDescription.mName = "Probe";
        owned.mEnabled = true;
        LoadedPlugin other;
        other.mDescription.mName = "Other";
        FalconPlugin *handle = PluginManager::toHandle(owned);
        CommandProbe probe;
        const FalconCommandDescriptor descriptor{"probe", "Probes", "/probe", FALCON_PERMISSION_ANY, &probeHandler,
                                                 &probe};
        require(api.registerCommand(handle, &descriptor) == 1, "the probe command was not registered");

        const char *modes[2] = {"fast", "slow"};
        const FalconCommandParameter parameters[2] = {{"mode", FALCON_COMMAND_PARAM_ENUM, 0, modes, 2},
                                                      {"count", FALCON_COMMAND_PARAM_INT, 1, nullptr, 0}};
        require(api.commandAddOverload(handle, "probe", parameters, 2) == 1, "the overload was refused");
        require(api.commandAddOverload(PluginManager::toHandle(other), "probe", parameters, 2) == 0,
                "another plugin changed the command");
        require(api.commandAddOverload(handle, "missing", parameters, 2) == 0, "a missing command took an overload");
        const FalconCommandParameter emptyEnum{"mode", FALCON_COMMAND_PARAM_ENUM, 0, nullptr, 0};
        require(api.commandAddOverload(handle, "probe", &emptyEnum, 1) == 0, "an enum without values was accepted");

        const Command *command = fixture.owner.getCommands().getCommand("probe");
        require(command != nullptr, "the command is not in the map");
        const std::vector<CommandOverloadData> overloads = command->getOverloads();
        require(overloads.size() == 1 && overloads[0].mParameters.size() == 2, "the overload replaced nothing");
        require(overloads[0].mParameters[0].mHasEnumData
                        && overloads[0].mParameters[0].mEnumData.mValues == std::vector<std::string>{"fast", "slow"},
                "the enum values were lost");
        require(overloads[0].mParameters[1].mType == CommandParamType::Int && overloads[0].mParameters[1].mOptional,
                "the int parameter was lost");
        const FalconCommandParameter rest{"message", FALCON_COMMAND_PARAM_RAWTEXT, 1, nullptr, 0};
        require(api.commandAddOverload(handle, "probe", &rest, 1) == 1, "the raw text overload was refused");
        const std::vector<CommandOverloadData> both = command->getOverloads();
        require(both.size() == 2 && both[1].mParameters.size() == 1
                        && both[1].mParameters[0].mType == CommandParamType::RawText && both[1].mParameters[0].mOptional,
                "the raw text parameter was lost");

        struct CommandPacketProbe {
            FalconPlayer *recipient = nullptr;
            std::string payload;
        } sent;
        const uint64_t sendId = api.subscribe(
                handle, FALCON_EVENT_DATA_PACKET_SEND, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *userData) {
                    const FalconServerApi &api = PluginServerApi::get();
                    if (api.eventPacketId(event) != static_cast<uint32_t>(MinecraftPacketIds::AvailableCommands))
                        return;
                    auto &sent = *static_cast<CommandPacketProbe *>(userData);
                    sent.recipient = api.eventPlayer(event);
                    uint32_t length = 0;
                    const uint8_t *payload = api.eventPacketData(event, &length);
                    sent.payload.assign(reinterpret_cast<const char *>(payload), length);
                    api.eventSetCancelled(event, 1);
                },
                &sent);
        const int didSend = api.playerSendCommands(fixture.playerHandle());
        api.unsubscribe(sendId);
        require(didSend == 1 && sent.recipient == fixture.playerHandle() && !sent.payload.empty(),
                "available commands did not reach the plugin send event");
        AvailableCommandsPacket packet;
        ReadOnlyBinaryStream stream(sent.payload);
        packet.read(stream, fixture.owner.getCodecContext());
        const auto advertised = std::find_if(packet.mCommands.begin(), packet.mCommands.end(),
                                             [](const CommandData &entry) { return entry.mName == "probe"; });
        require(advertised != packet.mCommands.end() && advertised->mOverloads.size() == 2
                        && advertised->mOverloads[1].mParameters.size() == 1
                        && advertised->mOverloads[1].mParameters[0].mType == CommandParamType::RawText
                        && advertised->mOverloads[1].mParameters[0].mOptional,
                "the outgoing list lost the optional raw text overload");

        fixture.player->setLoginState(ServerPlayer::LoginState::StartGameSent);
        require(api.playerSendCommands(fixture.playerHandle()) == 0, "commands went to a player not in the world");
        fixture.player->setLoginState(ServerPlayer::LoginState::Spawned);

        require(api.serverExecuteCommand("probe fast 3") == 1 && probe.calls == 1 && !probe.player,
                "the console did not run the command");
        require(probe.arguments == std::vector<std::string>{"fast", "3"}, "the console arguments were lost");
        require(api.playerExecuteCommand(fixture.playerHandle(), "probe slow") == 1 && probe.calls == 2 && probe.player,
                "the player did not run the command");
        require(api.serverExecuteCommand("") == 0, "an empty line ran");

        // the first overload takes the mode, the second any text
        require(api.commandSetPermission(PluginManager::toHandle(other), "probe", 1, "probe.text") == 0,
                "another plugin hid the command");
        require(api.commandSetPermission(handle, "probe", 2, "probe.text") == 0, "a missing overload took a node");
        const FalconCommandParameter count{"count", FALCON_COMMAND_PARAM_INT, 0, nullptr, 0};
        LoadedPlugin hidden;
        hidden.mDescription.mName = "Hidden";
        hidden.mEnabled = true;
        FalconPlugin *hiddenHandle = PluginManager::toHandle(hidden);
        CommandProbe hiddenProbe;
        const FalconCommandDescriptor hiddenDescriptor{"hidden", "Hidden", "/hidden", FALCON_PERMISSION_ANY,
                                                       &probeHandler, &hiddenProbe};
        require(api.registerCommand(hiddenHandle, &hiddenDescriptor) == 1
                        && api.commandAddOverload(hiddenHandle, "hidden", parameters, 1) == 1
                        && api.commandAddOverload(hiddenHandle, "hidden", &count, 1) == 1
                        && api.commandSetPermission(hiddenHandle, "hidden", 1, "hidden.count") == 1,
                "an overload took no node");
        FalconPlayer *runner = fixture.playerHandle();
        require(api.playerExecuteCommand(runner, "hidden slow") == 1 && hiddenProbe.calls == 1,
                "the overload without a node was refused");
        require(api.playerExecuteCommand(runner, "hidden 3") == 0 && hiddenProbe.calls == 1,
                "the handler ran for an overload the player lacks the node of");
        require(api.serverExecuteCommand("hidden 3") == 1 && hiddenProbe.calls == 2, "the console was refused");
        api.playerSetPermission(hiddenHandle, runner, "hidden.count", 1);
        require(api.playerExecuteCommand(runner, "hidden 3") == 1 && hiddenProbe.calls == 3, "the node did nothing");
        require(api.commandSetPermission(hiddenHandle, "hidden", -1, "hidden.all") == 1
                        && api.playerExecuteCommand(runner, "hidden slow") == 0 && hiddenProbe.calls == 3,
                "the command ran without its own node");
        require(api.senderArgumentText(nullptr, 0) == nullptr, "a line was given outside a command");
        fixture.owner.getPluginManager().getPermissions().clearPlugin(hidden);
        fixture.owner.getCommands().unregisterCommand("hidden");

        const char *aliases[3] = {"pr", "PROBER", "kick"};
        require(api.commandSetAliases(handle, "probe", aliases, 3) == 1, "the aliases were refused");
        require(api.commandSetAliases(PluginManager::toHandle(other), "probe", aliases, 1) == 0,
                "another plugin gave the command aliases");
        require(api.serverExecuteCommand("pr fast") == 1 && probe.calls == 3, "an alias did not run the command");
        require(api.serverExecuteCommand("prober slow") == 1 && probe.calls == 4,
                "an alias in another case did not run the command");
        require(fixture.owner.getCommands().getCommand("kick") != command, "an alias took another command's name");
        require(command->getAliases() == std::vector<std::string>{"pr", "prober"}, "the aliases were not kept");
        const char *replacement[1] = {"pb"};
        require(api.commandSetAliases(handle, "probe", replacement, 1) == 1, "the new aliases were refused");
        require(fixture.owner.getCommands().getCommand("pr") == nullptr
                        && fixture.owner.getCommands().getCommand("pb") == command,
                "the old aliases stayed in place of the new ones");
        fixture.owner.getCommands().unregisterCommand("probe");
        require(fixture.owner.getCommands().getCommand("pb") == nullptr, "an alias outlived its command");
    }

    struct MessageProbe {
        int calls = 0;
        std::string message;
        bool isDefault = false;
        std::string reason;
        const char *replacement = nullptr;
    };

    void messageHandler(FalconEvent *event, void *userData) {
        const FalconServerApi &api = PluginServerApi::get();
        auto &probe = *static_cast<MessageProbe *>(userData);
        probe.calls++;
        probe.message = api.eventMessage(event);
        probe.isDefault = api.eventMessageIsDefault(event) != 0;
        probe.reason = api.eventCause(event);
        if (probe.replacement != nullptr)
            api.eventSetMessage(event, probe.replacement);
    }

    void joinAndLeaveMessages(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin listener;
        listener.mDescription.mName = "Greeter";
        listener.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(listener);
        MessageProbe join;
        MessageProbe quit;
        const uint64_t joinId = api.subscribe(handle, FALCON_EVENT_PLAYER_JOIN, FALCON_PRIORITY_NORMAL, 0,
                                              &messageHandler, &join);
        const uint64_t quitId = api.subscribe(handle, FALCON_EVENT_PLAYER_QUIT, FALCON_PRIORITY_NORMAL, 0,
                                              &messageHandler, &quit);
        EventBus &bus = fixture.owner.getEventBus();

        PlayerJoinMessageBeforeEvent untouched(*fixture.player, "§eTester joined the game");
        bus.before().mPlayerJoinMessage.emit(untouched);
        require(join.calls == 1 && join.message == "§eTester joined the game" && join.isDefault,
                "the join event did not carry the game's message");
        require(untouched.mDefault, "a message left alone stopped being the game's own");

        join.replacement = "§aTester is here";
        PlayerJoinMessageBeforeEvent replaced(*fixture.player, "§eTester joined the game");
        bus.before().mPlayerJoinMessage.emit(replaced);
        require(!replaced.mDefault && replaced.mMessage == "§aTester is here", "the join message was not replaced");

        join.replacement = "";
        PlayerJoinMessageBeforeEvent silenced(*fixture.player, "§eTester joined the game");
        bus.before().mPlayerJoinMessage.emit(silenced);
        require(!silenced.mDefault && silenced.mMessage.empty(), "the join message was not emptied");

        quit.replacement = "§cTester went away";
        PlayerLeaveMessageBeforeEvent leaving(*fixture.player, "§eTester left the game", "Kicked by an operator");
        bus.before().mPlayerLeaveMessage.emit(leaving);
        require(quit.calls == 1 && quit.isDefault && quit.message == "§eTester left the game",
                "the quit event did not carry the game's message");
        require(quit.reason == "Kicked by an operator", "the quit event lost the reason");
        require(!leaving.mDefault && leaving.mMessage == "§cTester went away", "the leave message was not replaced");

        // a simulated player goes through the real join and leave, kicked with a reason
        join.replacement = nullptr;
        quit.replacement = nullptr;
        FalconPlayer *bot = api.serverSpawnSimulatedPlayer("Greeted", fixture.levelHandle(),
                                                           FalconVec3{4.5, 100.0, 4.5}, 0.0f,
                                                           FALCON_GAME_MODE_SURVIVAL);
        require(bot != nullptr, "the greeted player was refused");
        require(join.calls == 4 && join.message == "§eGreeted joined the game" && join.isDefault,
                "joining did not fire the join event before the message");
        const NetworkIdentifier botId = reinterpret_cast<ServerPlayer *>(bot)->getNetworkIdentifier();
        fixture.owner._disconnect(botId, DisconnectReason::Kicked, "Too loud");
        ServerTickProbe::removeSimulated(fixture.owner);
        require(quit.calls == 2 && quit.message == "§eGreeted left the game" && quit.reason == "Too loud",
                "leaving did not fire the quit event with the kick reason");

        api.unsubscribe(joinId);
        api.unsubscribe(quitId);

        MessageProbe chat;
        chat.replacement = "said for the player";
        const uint64_t chatId = api.subscribe(handle, FALCON_EVENT_PLAYER_CHAT, FALCON_PRIORITY_NORMAL, 0,
                                              &messageHandler, &chat);
        require(api.playerChat(fixture.playerHandle(), "hello\nsecond line") == 1 && chat.calls == 1
                        && chat.message == "hello",
                "a chat line for the player did not go through the chat event, one line only");
        require(api.playerChat(fixture.playerHandle(), "   ") == 0 && chat.calls == 1, "a blank chat line was said");
        const std::string speaker = fixture.player->getName();
        require(api.serverMute(speaker.c_str(), 90, "spam", "Test") && api.serverIsMuted(speaker.c_str()),
                "the plugin could not mute the player");
        require(api.playerChat(fixture.playerHandle(), "quiet") == 0 && chat.calls == 1,
                "the plugin could speak for a muted player");
        bool listed = false;
        for (uint32_t index = 0; index < api.serverMuteCount(); ++index)
            listed = listed || api.serverMutedName(index) == speaker;
        require(listed && api.serverMutedName(api.serverMuteCount()) == nullptr, "wrong mute list");
        require(api.serverUnmute(speaker.c_str()) && !api.serverIsMuted(speaker.c_str())
                        && api.playerChat(fixture.playerHandle(), "back") && chat.calls == 2,
                "the plugin could not restore chat");
        api.unsubscribe(chatId);
    }

    bool hasOutput(ServerNetworkHandler &owner, const std::string &identifier) {
        for (const ItemStack &output: owner.getRecipeOutputs()) {
            if (output.mDefinition != nullptr && output.mDefinition->getIdentifier() == identifier)
                return true;
        }
        return false;
    }

    void recipes(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin owned;
        owned.mDescription.mName = "Chef";
        FalconPlugin *handle = PluginManager::toHandle(owned);
        const size_t before = fixture.owner.getRecipeOutputs().size();

        const char *emeralds[4] = {"minecraft:emerald", "minecraft:emerald", "minecraft:emerald", "minecraft:emerald"};
        const FalconRecipeDescriptor shaped{"chef:emerald_block", 1, 2, 2, emeralds, 4, "minecraft:emerald_block", 1};
        require(api.registerRecipe(handle, &shaped) == 1, "the shaped recipe was refused");
        require(api.registerRecipe(handle, &shaped) == 0, "a taken identifier was registered twice");
        const FalconRecipeDescriptor wrongSize{"chef:wrong", 1, 2, 2, emeralds, 3, "minecraft:emerald_block", 1};
        require(api.registerRecipe(handle, &wrongSize) == 0, "a 2 x 2 recipe with three cells was accepted");
        const char *unknown[1] = {"minecraft:not_an_item"};
        const FalconRecipeDescriptor bad{"chef:bad", 0, 0, 0, unknown, 1, "minecraft:emerald", 1};
        require(api.registerRecipe(handle, &bad) == 0, "an unknown ingredient was accepted");

        require(fixture.owner.getRecipeOutputs().size() == before + 1, "the recipe book did not grow");
        require(hasOutput(fixture.owner, "minecraft:emerald_block"), "the recipe book misses the new recipe");

        require(api.removeRecipe("chef:emerald_block") == 1, "the plugin recipe was not removed");
        require(fixture.owner.getRecipeOutputs().size() == before, "the recipe book kept the removed recipe");

        // the first recipe in the book is a vanilla one: pack and plugin recipes come after
        const uint32_t source = fixture.owner.getRecipeSourceIndices().front();
        const std::string vanilla = CraftingRecipeTable::getRecipes()[source].mRecipeId;
        require(api.removeRecipe(vanilla.c_str()) == 1, "a vanilla recipe was not removed");
        require(fixture.owner.getRecipeOutputs().size() < before, "the vanilla recipe stayed in the book");
        require(api.removeRecipe(vanilla.c_str()) == 0, "a vanilla recipe was removed twice");
        require(api.removeRecipe("chef:never") == 0, "an unknown recipe was removed");
        CustomContentRegistry::getInstance().getDisabledRecipes().clear();
    }

    void wasmLevelHeights() {
        constexpr char module[] = R"((module
          (import "falcon:plugin/levels@1.1.5" "server-level" (func $level (param i32 i32)))
          (import "falcon:plugin/levels@1.1.5" "level-min-height" (func $min (param i32) (result i32)))
          (import "falcon:plugin/levels@1.1.5" "level-max-height" (func $max (param i32) (result i32)))
          (import "falcon:plugin/levels@1.1.5" "level-top-block-y" (func $top (param i32 i32 i32 i32 i32)))
          (memory (export "memory") 1)
          (func (export "falcon:plugin/plugin@1.1.5#on-enable") (result i32)
            (local $handle i32)
            (call $level (i32.const 0) (i32.const 0))
            (local.set $handle (i32.load (i32.const 4)))
            (if (i32.ne (call $min (local.get $handle)) (i32.const -64)) (then (return (i32.const 0))))
            (if (i32.ne (call $max (local.get $handle)) (i32.const 319)) (then (return (i32.const 0))))
            (call $top (local.get $handle) (i32.const 15) (i32.const 15) (i32.const 1) (i32.const 8))
            (if (i32.ne (i32.load8_u (i32.const 8)) (i32.const 1)) (then (return (i32.const 0))))
            (if (i32.ne (i32.load (i32.const 12)) (i32.const -64)) (then (return (i32.const 0))))
            (call $top (local.get $handle) (i32.const -17) (i32.const -17) (i32.const 0) (i32.const 8))
            (i32.eqz (i32.load8_u (i32.const 8))))))";
        LoadedPlugin plugin;
        plugin.mDescription.mName = "WasmLevelHeights";
        plugin.mDescription.mMain = "heights.wasm";
        const auto directory = ServerPaths::getRoot() / "plugins" / "WasmLevelHeights";
        plugin.mDirectory = directory.string();
        plugin.mDataFolder = (directory / "data").string();
        std::filesystem::create_directories(plugin.mDataFolder);

        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the heights module did not assemble");
        std::ofstream(directory / plugin.mDescription.mMain, std::ios::binary)
                .write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);
        require(WasmHost::load(plugin), "the Wasm height imports did not link");
        const PluginApiGuard::CallScope scope(&plugin);
        require(plugin.mCallbacks.onEnable(plugin.mCallbacks.userData) == 1, "Wasm returned incorrect heights");
        PluginServerApi::releasePlugin(plugin);
    }

    void levelHeights(const FalconServerApi &api, Fixture &fixture) {
        FalconLevel *level = fixture.levelHandle();
        require(api.levelMinHeight(level) == -64 && api.levelMaxHeight(level) == 319,
                "the Overworld build limits are wrong");
        FalconLevel *nether = api.serverLevel(FALCON_DIMENSION_NETHER);
        require(nether != nullptr && api.levelMinHeight(nether) == 0 && api.levelMaxHeight(nether) == 127,
                "the Nether build limits are wrong");
        FalconLevel *end = api.serverLevel(FALCON_DIMENSION_THE_END);
        require(end != nullptr && api.levelMinHeight(end) == 0 && api.levelMaxHeight(end) == 255,
                "the End build limits are wrong");

        int32_t y = 42;
        require(!api.levelTopBlockY(level, 15, 15, 0, &y) && y == 42,
                "an empty loaded column returned a block");
        require(!api.levelTopBlockY(level, -17, -17, 0, &y) && y == 42
                && !api.levelTopBlockY(level, -17, -17, 1, &y) && y == 42
                && !api.levelIsChunkLoaded(level, -2, -2),
                "the query found a block or loaded an absent chunk");

        LevelChunk *chunk = fixture.level->peekChunkPtr(0, 0);
        require(chunk != nullptr, "the fixture's chunk is missing");
        chunk->setBlock(15, 319, 15, BlockState("minecraft:water"));
        require(!api.levelTopBlockY(level, 15, 15, 1, &y) && y == 42,
                "a column containing only water returned a solid block");
        chunk->setBlock(15, -64, 15, BlockState("minecraft:stone"));
        require(api.levelTopBlockY(level, 15, 15, 0, &y) && y == 319,
                "the non-air query missed the water at the upper limit");
        require(api.levelTopBlockY(level, 15, 15, 1, &y) && y == -64,
                "the solid query missed the stone at the lower limit");
        require(!api.levelTopBlockY(level, 15, 15, 0, nullptr),
                "the query accepted a missing output pointer");
        require(api.levelHighestBlockY(level, 15, 15) == 319
                && api.levelHighestBlockY(level, -17, -17) == -65,
                "the legacy highest-block query changed");
        wasmLevelHeights();
        chunk->setBlock(15, 319, 15, BlockState{});
        chunk->setBlock(15, -64, 15, BlockState{});
    }

    void world(const FalconServerApi &api, Fixture &fixture) {
        FalconLevel *level = fixture.levelHandle();
        require(api.levelGameRuleCount(level) > 0, "the level has no game rules");
        require(std::string(api.levelGameRule(level, "keepinventory")) == "false", "keepinventory starts on");
        require(api.levelSetGameRule(level, "keepinventory", "true") == 1, "keepinventory was not set");
        require(std::string(api.levelGameRule(level, "keepinventory")) == "true", "keepinventory stayed off");
        require(api.levelSetGameRule(level, "keepinventory", "maybe") == 0, "a bad value was accepted");
        require(api.levelGameRule(level, "nothing") == nullptr, "an unknown rule has a value");

        require(api.serverSetDifficulty(FALCON_DIFFICULTY_HARD) == 1, "the difficulty was refused");
        require(api.serverDifficulty() == FALCON_DIFFICULTY_HARD, "the difficulty did not change");
        require(api.serverSetDifficulty(4) == 0, "difficulty 4 was accepted");

        const char *biome = api.levelBiome(level, FalconBlockPos{2, 64, 2});
        require(biome == nullptr || std::string(biome).rfind("minecraft:", 0) == 0, "the biome has no namespace");
        require(api.levelBiome(level, FalconBlockPos{2, 100000, 2}) == nullptr, "a biome above the world exists");

        fixture.level->setBlock(Vector3i(2, 95, 2), VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState(),
                                false);
        FalconBlockHit hit{};
        require(api.levelRaycastBlock(level, FalconVec3{2.5, 99.0, 2.5}, FalconVec3{0.0, -2.0, 0.0}, 10.0, 0, 0, &hit)
                        == 1,
                "the ray missed the stone");
        require(hit.block.x == 2 && hit.block.y == 95 && hit.block.z == 2 && hit.face == FALCON_FACE_UP,
                "the ray hit " + std::to_string(hit.block.y) + " face " + std::to_string(hit.face));
        require(std::fabs(hit.distance - 3.0) < 1e-4 && std::fabs(hit.position.y - 96.0) < 1e-4,
                "the ray stopped at " + std::to_string(hit.distance));
        require(api.levelRaycastBlock(level, FalconVec3{2.5, 99.0, 2.5}, FalconVec3{0.0, -1.0, 0.0}, 2.0, 0, 0, &hit)
                        == 0,
                "a short ray reached the stone");
        require(api.levelRaycastBlock(level, FalconVec3{2.5, 99.0, 2.5}, FalconVec3{}, 10.0, 0, 0, &hit) == 0,
                "a ray without a direction hit");

        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        double distance = 0.0;
        require(api.levelRaycastEntity(level, FalconVec3{2.5, 103.0, 2.5}, FalconVec3{0.0, -1.0, 0.0}, 10.0, nullptr,
                                       &distance)
                        == body,
                "the ray missed the player");
        require(std::fabs(distance - 1.2) < 1e-3, "the player was hit at " + std::to_string(distance));
        require(api.levelRaycastEntity(level, FalconVec3{2.5, 103.0, 2.5}, FalconVec3{0.0, -1.0, 0.0}, 10.0, body,
                                       &distance)
                        == nullptr,
                "the excluded player was hit");

        FalconEntity *found[4] = {};
        require(api.levelEntitiesInBox(level, FalconVec3{0.0, 99.0, 0.0}, FalconVec3{4.0, 101.0, 4.0}, found, 4) == 1
                        && found[0] == body,
                "the box does not hold the player");
        require(api.levelEntitiesInBox(level, FalconVec3{10.0, 99.0, 10.0}, FalconVec3{12.0, 101.0, 12.0}, found, 4)
                        == 0,
                "an empty box holds entities");

        require(api.levelPlaceStructure(level, "mystructure:missing", FalconBlockPos{0, 100, 0}, 0, 0, 1, 1.0f) == 0,
                "a missing structure was placed");
        require(api.levelPlaceStructure(level, "mystructure:missing", FalconBlockPos{0, 100, 0}, 4, 0, 1, 1.0f) == 0,
                "rotation 4 was accepted");

        require(api.levelAddTickingArea(level, "", FalconBlockPos{0, 0, 0}, FalconBlockPos{15, 0, 15}, 0) == 0,
                "an unnamed ticking area was added");
        require(api.levelAddTickingArea(level, "huge", FalconBlockPos{0, 0, 0}, FalconBlockPos{400, 0, 400}, 0) == 0,
                "a ticking area past the chunk limit was added");
        require(api.levelRemoveTickingArea(level, "missing") == 0, "a missing ticking area was removed");
        require(api.levelTickingAreaCount(level) == 0, "a ticking area appeared");
    }

    void entityGeometry(const FalconServerApi &api, Fixture &fixture) {
        World otherWorld(fixture.level->getWorldId() + 1, "Geometry test", 4, 0);
        NetworkIdentifier id;
        ServerPlayer player(id, 7002);
        player.moveToLevel(*fixture.level);
        player.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
        FalconEntity *body = api.playerEntity(reinterpret_cast<FalconPlayer *>(&player));
        FalconEntity *zombie = api.levelSpawnEntity(fixture.levelHandle(), "minecraft:zombie", {5.5, 104.0, 14.5});
        require(zombie != nullptr, "no zombie spawned for the geometry test");
        require(api.entityDistanceSquared(body, zombie) == 169.0
                        && api.entityDistanceSquared(zombie, body) == 169.0
                        && api.entityDistanceSquared(body, body) == 0.0,
                "distance squared did not use all three position axes");
        require(api.entityDistanceSquared(nullptr, body) == -1.0 && api.entityDistanceSquared(body, nullptr) == -1.0
                        && api.entityWidth(nullptr) == 0.0f && api.entityHeight(nullptr) == 0.0f,
                "invalid entities did not return geometry defaults");

        Level &nether = fixture.owner.getWorlds().getDefault().getLevel(DimensionType::Nether);
        player.moveToLevel(nether);
        require(api.entityDistanceSquared(body, zombie) == -1.0, "distance crossed dimensions");
        player.moveToLevel(otherWorld.getOverworld());
        require(api.entityDistanceSquared(body, zombie) == -1.0, "distance crossed worlds");
        player.moveToLevel(*fixture.level);

        player.setScale(2.0f);
        require(api.entityWidth(body) == 2.0f * MovementPhysics::PLAYER_WIDTH
                        && api.entityHeight(body) == 2.0f * MovementPhysics::PLAYER_HEIGHT,
                "the standing player collision dimensions ignored scale");
        player.getFlags().set(ActorFlag::Sneaking, true);
        require(api.entityHeight(body) == 2.0f * MovementPhysics::PLAYER_SNEAKING_HEIGHT,
                "the player collision height ignored sneaking");

        auto &actor = static_cast<ServerActor &>(*reinterpret_cast<Actor *>(zombie));
        const ActorSize size = actor.getSize();
        actor.setCollisionScale(0.5f);
        require(api.entityWidth(zombie) == size.mWidth * 0.5f && api.entityHeight(zombie) == size.mHeight * 0.5f,
                "the mob geometry ignored its collision scale");
        fixture.owner.removeActor(actor.getUniqueId());
        require(api.entityDistanceSquared(body, zombie) == -1.0, "distance accepted a removed entity");
    }

    void entitiesAndPlayers(const FalconServerApi &api, Fixture &fixture) {
        FalconLevel *level = fixture.levelHandle();
        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        FalconEntity *zombie = api.levelSpawnEntity(level, "minecraft:zombie", FalconVec3{6.5, 100.0, 6.5});
        require(zombie != nullptr, "no zombie spawned");

        require(api.serverEntity(api.entityRuntimeId(zombie)) == zombie, "the zombie was not found by its runtime id");
        require(api.serverEntity(api.entityRuntimeId(body)) == body, "the player was not found by their runtime id");
        require(api.serverEntity(0xFFFFFFFFull) == nullptr, "an unknown runtime id found something");

        api.entitySetNameTag(zombie, "Bob");
        uint32_t savedLength = 0;
        const uint8_t *saved = api.entityNbt(zombie, &savedLength);
        require(saved != nullptr && savedLength > 0, "the zombie has no saved state");
        const std::vector<uint8_t> savedBytes(saved, saved + savedLength);
        api.entitySetNameTag(zombie, "");
        const uint8_t noTag[3] = {0xff, 0x01, 0x02};
        require(api.entitySetNbt(zombie, noTag, 3) == 0, "garbage was loaded into the zombie");
        require(api.entitySetNbt(zombie, savedBytes.data(), (uint32_t) savedBytes.size()) == 1
                        && std::string(api.entityNameTag(zombie)) == "Bob" && api.entityIsAlive(zombie) == 1,
                "the zombie was not loaded back from its saved state");

        FalconItem *helmet = api.itemCreate("minecraft:diamond_helmet", 1);
        require(api.entitySetEquipment(zombie, FALCON_EQUIPMENT_HEAD, helmet) == 1, "the zombie took no helmet");
        FalconItem *worn = api.entityEquipment(zombie, FALCON_EQUIPMENT_HEAD);
        require(worn != nullptr && std::string(api.itemIdentifier(worn)) == "minecraft:diamond_helmet",
                "the zombie does not wear the helmet");
        api.itemDestroy(worn);
        require(api.entitySetEquipment(zombie, 7, helmet) == 0, "slot 7 took an item");
        require(api.entitySetEquipment(body, FALCON_EQUIPMENT_HEAD, helmet) == 0, "a player took mob equipment");
        api.itemDestroy(helmet);

        require(api.entityAddTag(zombie, "boss") == 1 && api.entityHasTag(zombie, "boss") == 1, "the tag was lost");
        require(api.entityAddTag(zombie, "boss") == 0, "a tag was added twice");
        require(api.entityTagCount(zombie) == 1 && std::string(api.entityTag(zombie, 0)) == "boss",
                "the tag is not listed");
        require(api.entityRemoveTag(zombie, "boss") == 1 && api.entityTagCount(zombie) == 0, "the tag stayed");

        require(api.entitySetAttackTarget(zombie, body) == 1, "the zombie refused the player as target");
        require(api.entityAttackTarget(zombie) == body, "the zombie does not target the player");
        require(api.entitySetAttackTarget(zombie, zombie) == 0, "the zombie targeted itself");
        require(api.entitySetAttackTarget(zombie, nullptr) == 1 && api.entityAttackTarget(zombie) == nullptr,
                "the target was not cleared");
        require(api.entitySetAttackTarget(body, zombie) == 0, "a player took an attack target");

        require(api.entityVehicle(body) == nullptr && api.entityPassengerCount(zombie) == 0, "something rides");
        require(api.entityMount(body, body) == 0, "the player mounted itself");

        FalconBlockPos spawn{};
        FalconDimension dimension = 9;
        api.playerClearSpawnPoint(fixture.playerHandle());
        require(api.playerSpawnPoint(fixture.playerHandle(), &spawn, &dimension) == 0, "a cleared spawn point is set");
        require(api.playerSetSpawnPoint(fixture.playerHandle(), level, FalconBlockPos{3, 90, -4}) == 1,
                "the spawn point was refused");
        require(api.playerSpawnPoint(fixture.playerHandle(), &spawn, &dimension) == 1 && spawn.x == 3 && spawn.y == 90
                        && spawn.z == -4 && dimension == FALCON_DIMENSION_OVERWORLD,
                "the spawn point did not stick");
        require(api.playerSetSpawnPoint(fixture.playerHandle(), level, FalconBlockPos{3, 100000, -4}) == 0,
                "a spawn point above the world was taken");

        require(api.playerLanguage(fixture.playerHandle()) != nullptr, "the player has no language");
        require(api.playerSkinId(fixture.playerHandle()) != nullptr, "the player has no skin id");
        uint32_t width = 1;
        uint32_t height = 1;
        uint32_t length = 1;
        api.playerSkinImage(fixture.playerHandle(), &width, &height, &length);
        require(length == width * height * 4 || length == 0, "the skin size does not match its pixels");

        const std::vector<uint8_t> pixels(64 * 64 * 4, 0x7f);
        require(api.playerSetSkin(fixture.playerHandle(), "plugin.skin", pixels.data(), (uint32_t) pixels.size(), 64, 32)
                        == 0,
                "a skin that lies about its size was taken");
        require(api.playerSetSkin(fixture.playerHandle(), "plugin.skin", pixels.data(), (uint32_t) pixels.size(), 64, 64)
                        == 1,
                "the skin was not set");
        api.playerSkinImage(fixture.playerHandle(), &width, &height, &length);
        require(std::string(api.playerSkinId(fixture.playerHandle())) == "plugin.skin" && width == 64 && height == 64
                        && length == pixels.size(),
                "the new skin is not the player's");

        const FalconVec3 at{0.0, 110.0, 0.0};
        const FalconVec3 turn{30.0, 90.0, 0.0};
        require(api.playerSetCamera(fixture.playerHandle(), "minecraft:free", &at, &turn, 1.0f,
                                    FALCON_CAMERA_EASE_IN_OUT_SINE) == 1,
                "the free camera was refused");
        require(api.playerSetCamera(fixture.playerHandle(), "minecraft:nothing", nullptr, nullptr, 0.0f, 0) == 0,
                "an unknown preset was accepted");
        require(api.playerFadeCamera(fixture.playerHandle(), 0.5f, 1.0f, 0.5f, 0xff0000) == 1, "the fade was refused");
        require(api.playerFadeCamera(fixture.playerHandle(), -1.0f, 1.0f, 0.5f, 0) == 0, "a negative fade was taken");
        api.playerClearCamera(fixture.playerHandle());

        FalconItem *pearl = api.itemCreate("minecraft:ender_pearl", 1);
        require(api.playerItemCooldown(fixture.playerHandle(), pearl) == 0, "a fresh pearl is cooling down");
        require(api.playerStartItemCooldown(fixture.playerHandle(), pearl, 20) == 1, "the cooldown was refused");
        require(api.playerItemCooldown(fixture.playerHandle(), pearl) == 20,
                "the pearl cools down for " + std::to_string(api.playerItemCooldown(fixture.playerHandle(), pearl)));
        api.itemDestroy(pearl);
        api.entityRemove(zombie);
    }

    void administration(const FalconServerApi &api, Fixture &fixture) {
        require(api.serverBan("Griefer", "Breaking things", "Test") == 1, "the ban was refused");
        require(api.serverIsBanned("Griefer") == 1 && api.serverIsBanned("Friend") == 0, "the ban list is wrong");
        bool listed = false;
        for (uint32_t index = 0; index < api.serverBanCount(); ++index)
            listed = listed || std::string(api.serverBannedName(index)) == "griefer";
        // the list keeps names in lower case, as the game does
        require(listed, "the banned name is not listed");
        require(api.serverPardon("Griefer") == 1 && api.serverIsBanned("Griefer") == 0, "the pardon was lost");
        require(api.serverPardon("Griefer") == 0, "a name was pardoned twice");

        require(api.serverBanIp("203.0.113.9", "", "Test") == 1 && api.serverIsIpBanned("203.0.113.9") == 1,
                "the address was not banned");
        require(api.serverPardonIp("203.0.113.9") == 1 && api.serverIsIpBanned("203.0.113.9") == 0,
                "the address stayed banned");

        require(api.serverAllowListAdd("Friend") == 1, "the allow list took nothing");
        require(api.serverAllowListCount() >= 1, "the allow list is empty");
        require(api.serverAllowListRemove("Friend") == 1 && api.serverAllowListRemove("Friend") == 0,
                "the allow list kept the name");
        api.serverSetAllowListEnabled(1);
        require(api.serverAllowListEnabled() == 1, "the allow list did not turn on");
        api.serverSetAllowListEnabled(0);
        require(api.serverAllowListEnabled() == 0, "the allow list did not turn off");

        api.serverSetMotd("Falcon event");
        require(std::string(api.serverMotd()) == "Falcon event", "the server list entry did not change");
        require(api.serverSetMaxPlayers(40) == 1 && api.serverMaxPlayers() == 40, "the player limit did not change");
        require(api.serverSetMaxPlayers(0) == 0, "a limit of 0 was accepted");
        require(api.serverTps() > 0.0 && api.serverTps() <= 20.0, "the tick rate is out of range");

        require(api.serverPluginVersion("Listed") == nullptr, "a plugin outside the manager has a version");
        require(api.serverPluginEnabled("Missing") == 0, "a missing plugin is enabled");
        require(api.serverPluginCount() == fixture.owner.getPluginManager().getPlugins().size(),
                "the plugin count differs");
    }

    // records what a handler saw; a set destination or amount is written back, a refusal cancels
    struct Probe {
        int calls = 0;
        bool cancel = false;
        bool moveTo = false;
        FalconVec3 to{};
        double amount = -1.0;
        std::string cause;
        FalconEffect effect{};
    };

    void probeHandler(FalconEvent *event, void *userData) {
        const FalconServerApi &api = PluginServerApi::get();
        auto &probe = *static_cast<Probe *>(userData);
        probe.calls++;
        probe.cause = api.eventCause(event);
        api.eventEffect(event, &probe.effect);
        if (probe.moveTo)
            api.eventSetTo(event, probe.to);
        if (probe.amount >= 0.0)
            api.eventSetAmount(event, probe.amount);
        if (probe.cancel)
            api.eventSetCancelled(event, 1);
    }

    void playerAndEntityEvents(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin listener;
        listener.mDescription.mName = "Listener";
        listener.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(listener);
        FalconEntity *body = api.playerEntity(fixture.playerHandle());

        Probe teleport;
        const uint64_t teleportId = api.subscribe(handle, FALCON_EVENT_PLAYER_TELEPORT, FALCON_PRIORITY_NORMAL, 0,
                                                  &probeHandler, &teleport);
        teleport.moveTo = true;
        teleport.to = FalconVec3{3.5, 101.0, 3.5};
        Vector3f destination(1.5f, 100.0f, 1.5f);
        EventSignal<ActorTeleportBeforeEvent> &teleportSignal = fixture.owner.getEventBus().before().mActorTeleport;
        ActorTeleportBeforeEvent allowed(*fixture.player, destination, TeleportCause::Command);
        teleportSignal.emit(allowed);
        require(!allowed.isCancelled(), "an allowed teleport was refused");
        require(teleport.calls == 1 && teleport.cause == "command", "the teleport event did not fire");
        require(std::fabs(destination.x - 3.5f) < 1e-4f, "the new destination was ignored");
        teleport.moveTo = false;
        teleport.cancel = true;
        ActorTeleportBeforeEvent cancelled(*fixture.player, destination, TeleportCause::Command);
        teleportSignal.emit(cancelled);
        require(cancelled.isCancelled(), "a cancelled teleport went through");
        api.unsubscribe(teleportId);

        Probe effect;
        effect.cancel = true;
        const uint64_t effectId = api.subscribe(handle, FALCON_EVENT_ENTITY_EFFECT_ADD, FALCON_PRIORITY_NORMAL, 0,
                                                &probeHandler, &effect);
        require(api.entityAddEffect(body, FALCON_EFFECT_HASTE, 100, 2, 1) == 0, "a refused effect was added");
        require(effect.calls == 1 && effect.effect.type == FALCON_EFFECT_HASTE && effect.effect.amplifier == 2
                        && effect.effect.duration == 100,
                "the effect event carried the wrong effect");
        api.unsubscribe(effectId);

        Probe heal;
        heal.amount = 1.0;
        const uint64_t healId = api.subscribe(handle, FALCON_EVENT_ENTITY_HEAL, FALCON_PRIORITY_NORMAL, 0,
                                              &probeHandler, &heal);
        fixture.player->setHealth(10.0f);
        fixture.player->heal(4.0f, HealCause::Regeneration);
        require(heal.calls == 1 && heal.cause == "regeneration", "the heal event did not fire");
        require(std::fabs(fixture.player->getHealth() - 11.0f) < 1e-4f, "the changed heal amount was ignored");
        api.unsubscribe(healId);

        Probe armor;
        const uint64_t armorId = api.subscribe(handle, FALCON_EVENT_PLAYER_ARMOR_CHANGE, FALCON_PRIORITY_NORMAL, 0,
                                               &probeHandler, &armor);
        PlayerInventory &inventory = fixture.player->getInventory();
        const ItemStack before[PlayerInventory::ARMOR_SIZE] = {inventory.getArmor(0), inventory.getArmor(1),
                                                               inventory.getArmor(2), inventory.getArmor(3)};
        inventory.setArmor(PlayerInventory::ARMOR_HEAD, fixture.owner.createItemStack("minecraft:iron_helmet", 1));
        PlayerArmorChangeAfterEvent armorChange(*fixture.player, before);
        fixture.owner.getEventBus().after().mPlayerArmorChange.emit(armorChange);
        require(armor.calls == 1, "one changed slot gave " + std::to_string(armor.calls) + " events");
        api.unsubscribe(armorId);

        Probe bucket;
        bucket.cancel = true;
        const uint64_t bucketId = api.subscribe(handle, FALCON_EVENT_PLAYER_BUCKET_FILL, FALCON_PRIORITY_NORMAL, 0,
                                                &probeHandler, &bucket);
        EventSignal<PlayerBucketUseBeforeEvent> &bucketSignal = fixture.owner.getEventBus().before().mPlayerBucketUse;
        const ItemStack emptyBucket = fixture.owner.createItemStack("minecraft:bucket", 1);
        PlayerBucketUseBeforeEvent fill(*fixture.player, *fixture.level, Vector3i(2, 100, 2), true, emptyBucket);
        bucketSignal.emit(fill);
        require(fill.isCancelled(), "a cancelled bucket fill went through");
        const ItemStack waterBucket = fixture.owner.createItemStack("minecraft:water_bucket", 1);
        PlayerBucketUseBeforeEvent empty(*fixture.player, *fixture.level, Vector3i(2, 100, 2), false, waterBucket);
        bucketSignal.emit(empty);
        require(!empty.isCancelled(), "emptying fired the fill listener");
        api.unsubscribe(bucketId);
    }

    void buildPortalFrame(Level &level, int32_t z) {
        // the inside stays the fresh chunk's air
        const BlockState obsidian = VanillaBlocks::fromIdentifier("minecraft:obsidian")->toBlockState();
        for (int32_t x = 10; x <= 13; ++x) {
            for (int32_t y = 100; y <= 104; ++y) {
                if (x == 10 || x == 13 || y == 100 || y == 104)
                    level.setBlock(Vector3i(x, y, z), obsidian, false);
            }
        }
    }

    void worldEvents(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin listener;
        listener.mDescription.mName = "WorldListener";
        listener.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(listener);

        Probe portal;
        portal.cancel = true;
        const uint64_t portalId = api.subscribe(handle, FALCON_EVENT_PORTAL_CREATE, FALCON_PRIORITY_NORMAL, 0,
                                                &probeHandler, &portal);
        buildPortalFrame(*fixture.level, 12);
        require(!ObsidianBlock::tryLightPortal(*fixture.level, Vector3i(11, 101, 12), &fixture.owner),
                "a refused portal lit");
        require(portal.calls == 1, "the portal event did not fire");
        require(fixture.level->getBlockState(11, 102, 12).mName != "minecraft:portal", "portal blocks appeared");
        portal.cancel = false;
        require(ObsidianBlock::tryLightPortal(*fixture.level, Vector3i(11, 101, 12), &fixture.owner),
                "an allowed portal did not light");
        require(fixture.level->getBlockState(11, 102, 12).mName == "minecraft:portal", "no portal block");
        api.unsubscribe(portalId);

        Probe spawn;
        spawn.cancel = true;
        const uint64_t spawnId = api.subscribe(handle, FALCON_EVENT_ITEM_SPAWN, FALCON_PRIORITY_NORMAL, 0,
                                               &probeHandler, &spawn);
        const ItemStack stone = fixture.owner.createItemStack("minecraft:stone", 1);
        require(fixture.owner.dropItem(*fixture.level, Vector3f(2.5f, 101.0f, 2.5f), stone, Vector3f(), 10) == nullptr,
                "a refused item appeared");
        require(spawn.calls == 1, "the item spawn event did not fire");
        api.unsubscribe(spawnId);
    }

    void monitorSpawnItems(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin listener;
        listener.mDescription.mName = "ItemMonitor";
        listener.mEnabled = true;
        FalconPlugin *plugin = PluginManager::toHandle(listener);
        struct SpawnProbe {
            FalconPlugin *plugin;
            bool editsRefused = false;
            bool copiesEditable = false;
            uint32_t observed = 0;
        };
        SpawnProbe probe{plugin};
        const uint64_t normal = api.subscribe(plugin, FALCON_EVENT_ITEM_SPAWN, FALCON_PRIORITY_NORMAL, 0,
            [](FalconEvent *event, void *) {
                const FalconServerApi &api = PluginServerApi::get();
                api.itemSetCount(api.eventItem(event), 2);
            }, nullptr);
        const uint64_t monitor = api.subscribe(plugin, FALCON_EVENT_ITEM_SPAWN, FALCON_PRIORITY_MONITOR, 0,
            [](FalconEvent *event, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                auto &state = *static_cast<SpawnProbe *>(data);
                FalconItem *item = api.eventItem(event);
                FalconItem *result = api.eventResult(event);
                FalconItem *copy = api.itemCopy(result);
                FalconItem *created = api.itemCreate("minecraft:stone", 1);
                api.itemSetCount(copy, 5);
                api.itemSetCustomName(copy, "copy");
                api.itemSetCount(created, 3);
                state.copiesEditable = api.itemCount(copy) == 5 && api.itemCustomName(copy) != nullptr
                                       && api.itemCount(created) == 3;
                api.eventSetResult(event, created);
                api.itemSetCount(item, 7);
                api.itemSetCount(result, 8);
                api.itemSetDamage(item, 9);
                api.itemSetCustomName(item, "changed");
                const char *lore[]{"changed"};
                api.itemSetLore(result, lore, 1);
                api.itemSetEnchantmentLevel(result, 0, 1);
                const char *blocks[]{"minecraft:stone"};
                int edits = api.itemSetNbt(result, nullptr, 0);
                edits += api.itemSetData(state.plugin, item, "monitor", "changed");
                edits += api.itemSetFlag(item, FALCON_ITEM_UNBREAKABLE, 1);
                edits += api.itemSetLockMode(result, FALCON_ITEM_LOCK_INVENTORY);
                edits += api.itemSetBlockList(result, FALCON_ITEM_CAN_DESTROY, blocks, 1);
                edits += api.itemSetDyeColor(item, 0x112233);
                state.editsRefused = edits == 0;
                api.itemDestroy(created);
                api.itemDestroy(copy);
            }, &probe);
        const uint64_t observer = api.subscribe(plugin, FALCON_EVENT_ITEM_SPAWN, FALCON_PRIORITY_MONITOR, 0,
            [](FalconEvent *event, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                static_cast<SpawnProbe *>(data)->observed = api.itemCount(api.eventResult(event));
            }, &probe);

        ItemStack stack = fixture.owner.createItemStack("minecraft:leather_helmet", 1);
        stack.mTag = Tag::ofCompound();
        stack.mTag.putString("test", "original tag");
        const Tag originalTag = stack.mTag;
        ItemSpawnBeforeEvent spawn(*fixture.level, Vector3f(2.5f, 101.0f, 2.5f), stack);
        fixture.owner.getEventBus().before().mItemSpawn.emit(spawn);
        api.unsubscribe(observer);
        api.unsubscribe(monitor);
        api.unsubscribe(normal);

        require(probe.editsRefused, "an item setter reported success in MONITOR");
        require(probe.copiesEditable, "a monitor could not edit an owned item");
        require(probe.observed == 2 && stack.mCount == 2 && stack.mDamage == 0 && stack.mTag == originalTag
                        && stack.mCanBreak.empty(),
                "a monitor changed the pending item spawn");
    }

    void monitorBlockDrops(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin listener;
        listener.mDescription.mName = "DropMonitor";
        listener.mEnabled = true;
        FalconPlugin *plugin = PluginManager::toHandle(listener);
        std::vector<ItemStack> drops{fixture.owner.createItemStack("minecraft:melon_slice", 3)};
        ItemStack unrelated = fixture.owner.createItemStack("minecraft:stone", 1);
        struct DropProbe {
            PluginManager &manager;
            std::vector<ItemStack> &drops;
            ItemStack &unrelated;
            FalconEvent *outer = nullptr;
            uint32_t normalSaw = 0;
            uint32_t monitorSaw = 0;
        };
        DropProbe probe{fixture.owner.getPluginManager(), drops, unrelated};

        const uint64_t innerNormal = api.subscribe(plugin, FALCON_EVENT_CAMPFIRE_COOK, FALCON_PRIORITY_NORMAL, 0,
            [](FalconEvent *event, void *) {
                const FalconServerApi &api = PluginServerApi::get();
                if (FalconItem *result = api.eventResult(event)) {
                    FalconItem *other = api.eventItem(event);
                    api.itemSetCount(other, 5);
                    api.itemSetCount(result, 8);
                    api.eventSetResult(event, other);
                    api.eventSetDrops(event, &other, 1);
                }
            }, nullptr);
        const uint64_t innerMonitor = api.subscribe(plugin, FALCON_EVENT_CAMPFIRE_COOK, FALCON_PRIORITY_MONITOR, 0,
            [](FalconEvent *, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                FalconEvent *outer = static_cast<DropProbe *>(data)->outer;
                api.itemSetCount(api.eventDropAt(outer, 0), 9);
                api.eventSetDrops(outer, nullptr, 0);
            }, &probe);
        const uint64_t normal = api.subscribe(plugin, FALCON_EVENT_BLOCK_BREAK, FALCON_PRIORITY_NORMAL, 0,
            [](FalconEvent *event, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                auto &state = *static_cast<DropProbe *>(data);
                state.outer = event;
                PluginEvent nested;
                nested.mType = FALCON_EVENT_CAMPFIRE_COOK;
                state.manager.dispatch(nested);
                FalconItem *drop = api.eventDropAt(event, 0);
                state.normalSaw = api.itemCount(drop);
                api.itemSetCount(drop, 4);
            }, &probe);
        const uint64_t monitor = api.subscribe(plugin, FALCON_EVENT_BLOCK_BREAK, FALCON_PRIORITY_MONITOR, 0,
            [](FalconEvent *event, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                auto &state = *static_cast<DropProbe *>(data);
                if (state.drops.empty())
                    return;
                state.outer = event;
                PluginEvent nested;
                nested.mType = FALCON_EVENT_CAMPFIRE_COOK;
                nested.mItem = &state.unrelated;
                nested.mResult = &state.drops.front();
                nested.mDrops = &state.drops;
                state.manager.dispatch(nested);
                api.itemSetCount(api.eventDropAt(event, 0), 10);
            }, &probe);
        const uint64_t observer = api.subscribe(plugin, FALCON_EVENT_BLOCK_BREAK, FALCON_PRIORITY_MONITOR, 0,
            [](FalconEvent *event, void *data) {
                const FalconServerApi &api = PluginServerApi::get();
                static_cast<DropProbe *>(data)->monitorSaw = api.itemCount(api.eventDropAt(event, 0));
            }, &probe);

        const BlockState block = VanillaBlocks::fromIdentifier("minecraft:melon_block")->toBlockState();
        int32_t experience = 0;
        PlayerDestroyBlockBeforeEvent breaking(*fixture.player, Vector3i(2, 100, 2), block, drops, experience);
        fixture.owner.getEventBus().before().mPlayerDestroyBlock.emit(breaking);
        api.unsubscribe(observer);
        api.unsubscribe(monitor);
        api.unsubscribe(normal);
        api.unsubscribe(innerMonitor);
        api.unsubscribe(innerNormal);

        require(probe.normalSaw == 3, "a nested monitor changed the enclosing normal handler's drops");
        require(unrelated.mCount == 5, "a nested normal handler could not change its own item");
        require(probe.monitorSaw == 4 && drops.size() == 1 && !drops.front().isAir() && drops.front().mCount == 4
                        && drops.front().mDefinition->getIdentifier() == "minecraft:melon_slice",
                "a nested callback or a monitor changed the block drops");
    }

    // packets such as UpdateAbilities name the player by this id, which outlives the session's runtime id
    void windowClosed(FalconPlayer *, uint32_t window, void *userData) {
        auto &closes = *static_cast<std::vector<uint32_t> *>(userData);
        closes.push_back(window);
    }

    void pluginWindows(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin owned;
        owned.mDescription.mName = "Menus";
        owned.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(owned);
        std::vector<uint32_t> closes;
        const FalconWindowDescriptor chest{0, FalconBlockPos{2, 102, 2}, -1, 27, &windowClosed, &closes};
        const uint32_t window = api.playerOpenWindow(handle, fixture.playerHandle(), &chest);
        require(window != 0, "the window did not open");
        require(api.playerOpenWindow(handle, fixture.playerHandle(), &chest) == 0, "a second window opened over the first");
        const FalconWindowDescriptor empty{0, FalconBlockPos{2, 102, 2}, -1, 0, &windowClosed, &closes};
        require(api.playerOpenWindow(handle, fixture.playerHandle(), &empty) == 0, "a window without slots opened");
        require(fixture.player->getInventoryManager().getCurrentWindowType() == ContainerType::Container,
                "container type 0 did not open a chest");

        FalconItem *diamonds = api.itemCreate("minecraft:diamond", 5);
        require(api.playerSetWindowItem(fixture.playerHandle(), window, 3, diamonds) == 1, "the slot was not set");
        require(api.playerSetWindowItem(fixture.playerHandle(), window, 27, diamonds) == 0, "a slot past the size was set");
        api.itemDestroy(diamonds);
        FalconItem *read = api.playerWindowItem(fixture.playerHandle(), window, 3);
        require(read != nullptr && std::string(api.itemIdentifier(read)) == "minecraft:diamond" && api.itemCount(read) == 5,
                "the slot did not read back");
        api.itemDestroy(read);
        require(fixture.player->getInventoryManager().getContainer() != nullptr, "the window is not the open container");

        api.playerCloseWindow(fixture.playerHandle(), window + 1);
        require(closes.empty(), "another window id closed the window");
        api.playerCloseWindow(fixture.playerHandle(), window);
        require(closes == std::vector<uint32_t>{window}, "the close handler did not run once with the window");
        require(api.playerWindowItem(fixture.playerHandle(), window, 3) == nullptr, "a closed window still read");
        // the client confirms the close before another window opens
        fixture.player->getInventoryManager().onClientRemoveWindow(window);
        const uint32_t again = api.playerOpenWindow(handle, fixture.playerHandle(), &chest);
        require(again != 0, "a window did not open once the first closed");
        api.playerCloseWindow(fixture.playerHandle(), again);
        fixture.player->getInventoryManager().onClientRemoveWindow(again);
        require(closes.size() == 2, "the second window's handler did not run");

        const uint32_t chestId = api.serverBlockNetworkId("minecraft:chest", "{\"minecraft:cardinal_direction\":\"north\"}");
        require(api.levelSetBlock(fixture.levelHandle(), FalconBlockPos{3, 101, 3}, "minecraft:chest",
                                  "{\"minecraft:cardinal_direction\":\"north\"}") == 1,
                "the chest was not placed");
        require(chestId != 0 && chestId == (uint32_t) fixture.level->getBlockState(3, 101, 3).getHash(),
                "the chest's network id is not the one Falcon sends it by");
        require(api.serverBlockNetworkId("minecraft:not_a_block", "{}") == 0, "an unknown block has a network id");
        require(api.serverBlockNetworkId("chest", "{\"minecraft:cardinal_direction\":\"north\"}") == chestId,
                "the namespace changed the id");
    }

    void containerClosed(FalconPlayer *, FalconContainerCloseReason reason, void *userData) {
        static_cast<std::vector<uint32_t> *>(userData)->push_back(reason);
    }

    void pluginContainers(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin owned;
        owned.mDescription.mName = "Containers";
        owned.mEnabled = true;
        LoadedPlugin stranger;
        stranger.mDescription.mName = "Stranger";
        stranger.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(owned);
        FalconPlayer *viewer = fixture.playerHandle();
        InventoryManager &inventories = fixture.player->getInventoryManager();
        std::vector<uint32_t> closes;

        require(api.containerCreate(handle, 0) == nullptr && api.containerCreate(handle, 55) == nullptr,
                "a container of a refused size was made");
        FalconContainer *container = api.containerCreate(handle, 54);
        require(container != nullptr && api.containerSize(container) == 54, "the container was not made");

        FalconItem *diamonds = api.itemCreate("minecraft:diamond", 5);
        require(api.containerSetItem(container, 53, diamonds) == 1, "the slot was not set");
        require(api.containerSetItem(container, 54, diamonds) == 0, "a slot past the size was set");
        api.itemDestroy(diamonds);

        const bool ready = fixture.player->hasSpawnChunksReady();
        fixture.player->setSpawnChunksReady(false);
        require(api.playerOpenContainer(handle, viewer, container, "Menu", &containerClosed, &closes)
                        == FALCON_CONTAINER_PLAYER_NOT_READY,
                "a player still loading got the screen");
        fixture.player->setSpawnChunksReady(true);
        require(api.playerOpenContainer(PluginManager::toHandle(stranger), viewer, container, "", nullptr, nullptr)
                        == FALCON_CONTAINER_INVALID,
                "another plugin opened the container");
        require(api.playerOpenContainer(handle, viewer, container, std::string(257, 'x').c_str(), nullptr, nullptr)
                        == FALCON_CONTAINER_INVALID,
                "a title past the limit was taken");

        std::vector<uint32_t> windows;
        const FalconWindowDescriptor chest{0, FalconBlockPos{2, 102, 2}, -1, 0, &windowClosed, &windows};
        const NetworkIdentifier secondId("Second", 7003);
        ServerPlayer &second = fixture.owner.getPlayers().try_emplace(secondId, secondId, 7003).first->second;
        second.setName("Second");
        second.getAttributes() = ActorAttributes::createPlayerDefaults();
        second.moveToLevel(*fixture.level);
        second.setLoginState(ServerPlayer::LoginState::Spawned);
        second.setSpawnChunksReady(true);
        auto &secondInventory = second.getInventoryManager();
        secondInventory.attach(&second, &fixture.owner);
        auto *secondViewer = reinterpret_cast<FalconPlayer *>(&second);
        uint64_t secondSession = 0;
        int secondCount = -1;
        std::vector<std::string> titles;
        uint64_t session = 0;
        fixture.owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &recipient, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            const auto packetId = Packet::peekId(header, sender, client);
            if (recipient == secondId && packetId == MinecraftPacketIds::InventoryContent) {
                ReadOnlyBinaryStream stream(data);
                InventoryContentPacket content;
                content.readHeader(stream);
                content.read(stream, fixture.owner.getCodecContext());
                if (content.mContents.size() == 54)
                    secondCount = content.mContents[53].mCount;
            }
            if (packetId == MinecraftPacketIds::VirtualContainerOpen) {
                ReadOnlyBinaryStream stream(data);
                VirtualContainerOpenPacket open;
                open.readHeader(stream);
                open.read(stream, fixture.owner.getCodecContext());
                titles.push_back(open.mTitle);
                if (recipient == secondId)
                    secondSession = open.mSessionId;
                else
                    session = open.mSessionId;
            }
            return false;
        });
        const auto open = [&] {
            return api.playerOpenContainer(handle, viewer, container, "Menu", &containerClosed, &closes);
        };
        const auto answer = [&] {
            inventories.onClientCloseVirtualContainer(session, VirtualContainerCloseCause::UserClosed);
        };

        require(open() == FALCON_CONTAINER_OPENED, "the container did not open");
        require(titles == std::vector<std::string>{"Menu"}, "the screen has the wrong title");
        require(inventories.getContainer() != nullptr
                        && inventories.getContainer()->getContainerItem(53).mCount == 5,
                "item stack requests do not reach the container");
        require(open() == FALCON_CONTAINER_SCREEN_OPEN, "a second screen opened over the first");

        require(api.playerOpenContainerWindow(handle, viewer, container, &chest) == 0,
                "a window opened over an active virtual screen");
        require(api.playerOpenContainer(handle, secondViewer, container, "Shared", nullptr, nullptr)
                        == FALCON_CONTAINER_OPENED && secondCount == 5, "the second viewer missed the initial contents");
        ItemStack changed = inventories.getContainer()->getContainerItem(53);
        changed.mCount = 3;
        inventories.getContainer()->setContainerItem(53, changed);
        secondInventory.flushOpenContainer();
        require(secondCount == 3, "the second viewer missed a slot change");
        require(api.playerCloseContainer(viewer, container) == 1, "the screen was not asked to close");
        require(api.playerOpenContainerWindow(handle, viewer, container, &chest) == 0,
                "a window opened over a closing virtual screen");
        require(api.playerCloseContainer(viewer, container) == 0, "a closing screen was asked again");
        require(closes.empty(), "the close handler ran before the client's answer");
        require(open() == FALCON_CONTAINER_PREVIOUS_SCREEN_CLOSING, "a screen opened over a closing one");
        answer();
        require(closes == std::vector<uint32_t>{FALCON_CONTAINER_CLOSED_BY_SERVER}, "the close reason is wrong");
        require(secondInventory.getContainer() != nullptr && secondInventory.getContainer()->getContainerItem(53).mCount == 3,
                "closing one screen closed the other viewer");
        changed.mCount = 5;
        secondInventory.getContainer()->setContainerItem(53, changed);
        secondInventory.flushOpenContainer();
        require(secondCount == 5, "the remaining viewer could not use the shared container");
        secondInventory.onClientCloseVirtualContainer(secondSession, VirtualContainerCloseCause::UserClosed);
        fixture.owner.erasePlayer(secondId);
        closes.clear();

        require(open() == FALCON_CONTAINER_OPENED, "the container did not open again");
        answer();
        require(closes == std::vector<uint32_t>{FALCON_CONTAINER_CLOSED_BY_PLAYER}, "the player's close is wrong");
        closes.clear();

        // the same slots through a window
        const uint32_t window = api.playerOpenContainerWindow(handle, viewer, container, &chest);
        require(window != 0, "the container did not open as a window");
        require(inventories.getContainer()->getContainerItem(53).mCount == 5, "the window shows other slots");
        require(api.playerCloseContainer(viewer, container) == 1 && windows == std::vector<uint32_t>{window},
                "the window did not close");
        inventories.onClientRemoveWindow((int) window);

        // the plugin stops before the client answers: its handler runs once and never after
        require(open() == FALCON_CONTAINER_OPENED, "the container did not open a third time");
        PluginContainers::getInstance().removePlugin(owned);
        require(closes == std::vector<uint32_t>{FALCON_CONTAINER_CLOSED_BY_SERVER},
                "the stopped plugin's handler did not run once");
        require(api.containerSize(container) == 0 && api.containerItem(container, 53) == nullptr,
                "the stopped plugin's container is still there");
        answer();
        require(closes.size() == 1, "the client's answer reached a stopped plugin");

        fixture.owner.getNetworkHandler().setOutboundFilter(nullptr);
        fixture.player->setSpawnChunksReady(ready);
    }

    void wasmWindowsAndMetadata(Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.0.6" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/server@1.0.6" "server-item-info" (func $info (param i32 i32 i32)))
          (import "falcon:plugin/players@1.0.6" "player-open-window"
            (func $open (param i64 i32 i32 i32 i32 i64 i32 i32 i32) (result i32)))
          (import "falcon:plugin/players@1.0.6" "player-set-name-tag"
            (func $tag (param i64 i32 i32) (result i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester")
          (data (i32.const 144) "minecraft:diamond_sword")
          (data (i32.const 176) "Window closed")
          (global $player (mut i64) (i64.const 0))
          (global $window (mut i32) (i32.const 0))
          (global $closed (mut i32) (i32.const 0))
          (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
            (i32.const 256))
          (func (export "falcon:plugin/plugin@1.0.6#on-enable") (result i32)
            (call $info (i32.const 144) (i32.const 23) (i32.const 16))
            (if (i32.ne (i32.load8_u (i32.const 16)) (i32.const 1))
              (then (return (i32.const 0))))
            (if (i32.ne (i32.load (i32.const 32)) (i32.const 1561))
              (then (return (i32.const 0))))
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (if (i32.ne (i32.load8_u (i32.const 0)) (i32.const 1))
              (then (return (i32.const 0))))
            (global.set $player (i64.load (i32.const 8)))
            (global.set $window (call $open (global.get $player) (i32.const 0)
              (i32.const 2) (i32.const 102) (i32.const 2) (i64.const -1)
              (i32.const 27) (i32.const 1) (i32.const 42)))
            (i32.ne (global.get $window) (i32.const 0)))
          (func (export "falcon:plugin/plugin@1.0.6#on-window-close") (param $handler i32) (param $who i64) (param $id i32)
            (global.set $closed
              (i32.and (i32.eq (local.get $handler) (i32.const 42))
                (i32.and (i64.eq (local.get $who) (global.get $player))
                         (i32.eq (local.get $id) (global.get $window))))))
          (func (export "falcon:plugin/plugin@1.0.6#on-disable")
            (if (global.get $closed)
              (then (drop (call $tag (global.get $player) (i32.const 176) (i32.const 13))))))))";
        const auto root = ServerPaths::getRoot() / "wasm-fixture";
        const auto directory = root / "WasmWindows";
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name":"WasmWindows","version":"1.0.0","main":"windows.wasm","runtime":"wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the window module did not assemble");
        std::ofstream(directory / "windows.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        auto &plugins = fixture.owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        auto &inventories = fixture.player->getInventoryManager();
        const int window = inventories.getContainerWindowId();
        require(inventories.getPluginWindow(window) != nullptr, "the Wasm plugin did not read item info and open a window");

        plugins.disableAll();
        require(inventories.getPluginWindow(window) == nullptr, "the disabled Wasm plugin left a window open");
        require(fixture.player->getPluginNameTag() == "Window closed",
                "Wasm did not receive the correct close callback before on-disable");
        inventories.onClientRemoveWindow(window);
    }

    void wasmContainers(Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.1.6" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/players@1.1.6" "container-create" (func $create (param i32) (result i32)))
          (import "falcon:plugin/players@1.1.6" "container-size" (func $size (param i32) (result i32)))
          (import "falcon:plugin/players@1.1.6" "player-open-container"
            (func $open (param i64 i32 i32 i32 i32 i32 i32) (result i32)))
          (import "falcon:plugin/players@1.1.6" "player-set-name-tag"
            (func $tag (param i64 i32 i32) (result i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester")
          (data (i32.const 144) "Shop")
          (data (i32.const 176) "Container closed")
          (global $player (mut i64) (i64.const 0))
          (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
            (i32.const 256))
          (func (export "falcon:plugin/plugin@1.1.6#on-enable") (result i32)
            (local $container i32)
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (global.set $player (i64.load (i32.const 8)))
            (if (i32.ne (call $create (i32.const 55)) (i32.const 0))
              (then (return (i32.const 0))))
            (local.set $container (call $create (i32.const 27)))
            (if (i32.ne (call $size (local.get $container)) (i32.const 27))
              (then (return (i32.const 0))))
            (if (i32.ne (call $size (i32.const 99)) (i32.const 0))
              (then (return (i32.const 0))))
            (i32.eqz (call $open (global.get $player) (local.get $container)
              (i32.const 1) (i32.const 144) (i32.const 4) (i32.const 1) (i32.const 7))))
          (func (export "falcon:plugin/plugin@1.1.6#on-container-close") (param $handler i32) (param $who i64) (param $reason i32)
            (if (i32.and (i32.eq (local.get $handler) (i32.const 7))
                  (i32.and (i64.eq (local.get $who) (global.get $player)) (i32.eqz (local.get $reason))))
              (then (drop (call $tag (local.get $who) (i32.const 176) (i32.const 16))))))))";
        const auto root = ServerPaths::getRoot() / "wasm-containers";
        const auto directory = root / "WasmContainers";
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name":"WasmContainers","version":"1.0.0","main":"containers.wasm","runtime":"wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr,
                "the container module did not assemble");
        std::ofstream(directory / "containers.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        const bool ready = fixture.player->hasSpawnChunksReady();
        fixture.player->setSpawnChunksReady(true);
        uint64_t session = 0;
        fixture.owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            if (Packet::peekId(header, sender, client) == MinecraftPacketIds::VirtualContainerOpen) {
                ReadOnlyBinaryStream stream(data);
                VirtualContainerOpenPacket open;
                open.readHeader(stream);
                open.read(stream, fixture.owner.getCodecContext());
                require(open.mTitle == "Shop", "the Wasm title was lost");
                session = open.mSessionId;
            }
            return false;
        });

        auto &plugins = fixture.owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        auto &inventories = fixture.player->getInventoryManager();
        require(inventories.getVirtualContainer() != nullptr, "the Wasm plugin did not open its container");
        inventories.onClientCloseVirtualContainer(session, VirtualContainerCloseCause::UserClosed);
        require(fixture.player->getPluginNameTag() == "Container closed", "Wasm did not hear the screen close");

        plugins.disableAll();
        fixture.owner.getNetworkHandler().setOutboundFilter(nullptr);
        fixture.player->setSpawnChunksReady(ready);
    }

    // a node of package 1.2.0 on a command, and the line its handler reads as typed
    void wasmCommands(const FalconServerApi &api, Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/commands@1.2.0" "register-command"
            (func $register (param i32 i32 i32 i32 i32 i32 i32 i32) (result i32)))
          (import "falcon:plugin/commands@1.2.0" "command-set-permission"
            (func $node (param i32 i32 i32 i32 i32) (result i32)))
          (import "falcon:plugin/commands@1.2.0" "sender-argument-text" (func $text (param i32 i32)))
          (import "falcon:plugin/commands@1.2.0" "sender-player" (func $sender (param i32)))
          (import "falcon:plugin/players@1.2.0" "player-set-name-tag"
            (func $tag (param i64 i32 i32) (result i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "wasmtag")
          (data (i32.const 144) "tag.set")
          (global $next (mut i32) (i32.const 1024))
          (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
            (local $at i32)
            (local.set $at (global.get $next))
            (global.set $next (i32.add (global.get $next) (i32.add (local.get 3) (i32.const 8))))
            (local.get $at))
          (func (export "falcon:plugin/plugin@1.2.0#on-enable") (result i32)
            (if (i32.eqz (call $register (i32.const 128) (i32.const 7) (i32.const 0) (i32.const 0) (i32.const 0)
                  (i32.const 0) (i32.const 0) (i32.const 5)))
              (then (return (i32.const 0))))
            (if (call $node (i32.const 128) (i32.const 6) (i32.const -1) (i32.const 144) (i32.const 7))
              (then (return (i32.const 0))))
            (call $node (i32.const 128) (i32.const 7) (i32.const -1) (i32.const 144) (i32.const 7)))
          (func (export "falcon:plugin/plugin@1.2.0#on-command") (param $handler i32) (param i32 i32) (result i32)
            (call $text (i32.const 9) (i32.const 0))
            (if (i32.load8_u (i32.const 0))
              (then (return (i32.const 0))))
            (call $text (i32.const 1) (i32.const 0))
            (call $sender (i32.const 16))
            (if (i32.eqz (i32.and (i32.eq (local.get $handler) (i32.const 5)) (i32.load8_u (i32.const 0))))
              (then (return (i32.const 0))))
            (call $tag (i64.load (i32.const 24)) (i32.load (i32.const 4)) (i32.load (i32.const 8))))))";
        const auto root = ServerPaths::getRoot() / "wasm-commands";
        const auto directory = root / "WasmCommands";
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name":"WasmCommands","version":"1.0.0","main":"commands.wasm","runtime":"wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the command module did not assemble");
        std::ofstream(directory / "commands.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        auto &plugins = fixture.owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        FalconPlayer *runner = fixture.playerHandle();
        require(api.playerExecuteCommand(runner, "wasmtag first two  \"words\"") == 0,
                "a Wasm command ran without its node");
        LoadedPlugin giver;
        api.playerSetPermission(PluginManager::toHandle(giver), runner, "tag.set", 1);
        require(api.playerExecuteCommand(runner, "wasmtag first two  \"words\"") == 1, "the node did nothing");
        require(fixture.player->getPluginNameTag() == "two  \"words\"", "Wasm did not read the line as typed");
        plugins.getPermissions().clearPlugin(giver);
        plugins.disableAll();
    }

    // functions of package 1.0.7, the level a simulated player spawn takes, and a trap dropping registrations
    void wasmParityAndTraps(const FalconServerApi &api, Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.0.7" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/levels@1.0.7" "server-level" (func $level (param i32 i32)))
          (import "falcon:plugin/levels@1.0.7" "level-get-block-layer"
            (func $layer (param i32 i32 i32 i32 i32 i32)))
          (import "falcon:plugin/players@1.0.7" "player-set-scale" (func $setScale (param i64 f32) (result i32)))
          (import "falcon:plugin/players@1.0.7" "player-scale" (func $scale (param i64) (result f32)))
          (import "falcon:plugin/players@1.0.7" "server-spawn-simulated-player"
            (func $spawn (param i32 i32 i32 f64 f64 f64 f32 i32 i32)))
          (import "falcon:plugin/events@1.0.7" "subscribe" (func $subscribe (param i32 i32 i32) (result i64)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester")
          (data (i32.const 144) "Bot_9")
          (global $next (mut i32) (i32.const 1024))
          (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
            (local $at i32)
            (local.set $at (global.get $next))
            (global.set $next (i32.add (global.get $next) (i32.add (local.get 3) (i32.const 8))))
            (local.get $at))
          (func (export "falcon:plugin/plugin@1.0.7#on-enable") (result i32)
            (local $player i64)
            (local $handle i32)
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (local.set $player (i64.load (i32.const 8)))
            (if (i32.eqz (call $setScale (local.get $player) (f32.const 2)))
              (then (return (i32.const 0))))
            (if (f32.ne (call $scale (local.get $player)) (f32.const 2))
              (then (return (i32.const 0))))
            (call $level (i32.const 0) (i32.const 16))
            (local.set $handle (i32.load (i32.const 20)))
            (call $layer (local.get $handle) (i32.const 0) (i32.const 64) (i32.const 0) (i32.const 0) (i32.const 32))
            (if (i32.ne (i32.load8_u (i32.const 32)) (i32.const 1))
              (then (return (i32.const 0))))
            (call $spawn (i32.const 144) (i32.const 5) (local.get $handle) (f64.const 4.5) (f64.const 100)
              (f64.const 4.5) (f32.const 0) (i32.const 0) (i32.const 64))
            (call $layer (local.get $handle) (i32.const 0) (i32.const 64) (i32.const 0) (i32.const 0) (i32.const 32))
            (if (i32.ne (i32.load8_u (i32.const 32)) (i32.const 0))
              (then (return (i32.const 0))))
            (i64.ne (call $subscribe (i32.const 23) (i32.const 2) (i32.const 0)) (i64.const 0)))
          (func (export "falcon:plugin/plugin@1.0.7#on-event") (param i64)
            unreachable)))";
        const auto root = ServerPaths::getRoot() / "wasm-parity";
        const auto directory = root / "WasmParity";
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name":"WasmParity","version":"1.0.0","main":"parity.wasm","runtime":"wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the parity module did not assemble");
        std::ofstream(directory / "parity.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        ServerTickProbe::reserveSpawns(fixture.owner);
        auto &plugins = fixture.owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        require(plugins.hasSubscribers(FALCON_EVENT_SERVER_TICK),
                "the 1.0.7 module did not scale the player, read a block layer, give its level away and subscribe");
        require(api.playerScale(fixture.playerHandle()) == 2.0f, "the Wasm scale did not reach the player");

        PluginEvent tick;
        tick.mType = FALCON_EVENT_SERVER_TICK;
        plugins.dispatch(tick);
        require(!plugins.hasSubscribers(FALCON_EVENT_SERVER_TICK), "a trapped Wasm plugin kept its subscription");
        plugins.disableAll();

        api.playerSetScale(fixture.playerHandle(), 1.0f);
        if (FalconPlayer *bot = api.findPlayer("Bot_9")) {
            api.playerRemoveSimulated(bot);
            ServerTickProbe::removeSimulated(fixture.owner);
        }
    }

    // a module built for 1.0.8 links its imports and runs its callbacks under that package name
    void wasmPackage108(const FalconServerApi &api, Fixture &fixture) {
        constexpr char module[] = R"((module
          (import "falcon:plugin/server@1.0.8" "find-player" (func $find (param i32 i32 i32)))
          (import "falcon:plugin/players@1.0.8" "player-experience" (func $experience (param i64 i32) (result i32)))
          (import "falcon:plugin/players@1.0.8" "player-add-experience"
            (func $addExperience (param i64 i32) (result i32)))
          (memory (export "memory") 1)
          (data (i32.const 128) "Tester")
          (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
            (i32.const 256))
          (func (export "falcon:plugin/plugin@1.0.8#on-enable") (result i32)
            (local $player i64)
            (local $before i32)
            (call $find (i32.const 128) (i32.const 6) (i32.const 0))
            (if (i32.ne (i32.load8_u (i32.const 0)) (i32.const 1))
              (then (return (i32.const 0))))
            (local.set $player (i64.load (i32.const 8)))
            (local.set $before (call $experience (local.get $player) (i32.const 0)))
            (i32.eq (call $addExperience (local.get $player) (i32.const 7))
                    (i32.add (local.get $before) (i32.const 7))))))";
        const auto root = ServerPaths::getRoot() / "wasm-package-108";
        const auto directory = root / "WasmPackage108";
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name":"WasmPackage108","version":"1.0.0","main":"package.wasm","runtime":"wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(module, sizeof(module) - 1, &wasm) == nullptr, "the 1.0.8 module did not assemble");
        std::ofstream(directory / "package.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        const int32_t before = api.playerExperience(fixture.playerHandle(), FALCON_XP_TOTAL);
        auto &plugins = fixture.owner.getPluginManager();
        plugins.loadAll(root.string());
        plugins.enableAll();
        require(api.playerExperience(fixture.playerHandle(), FALCON_XP_TOTAL) == before + 7,
                "the 1.0.8 module did not link or did not give the player experience");
        plugins.disableAll();
    }

    void uniqueId(const FalconServerApi &api, Fixture &fixture) {
        fixture.player->setUniqueId(-4242);
        require(api.playerUniqueId(fixture.playerHandle()) == -4242, "the player's unique id was not the one they keep");
        require(api.playerUniqueId(fixture.playerHandle()) != (int64_t) api.entityRuntimeId(api.playerEntity(fixture.playerHandle())),
                "the unique id was the runtime id");
    }

    void simulatedPlayers(const FalconServerApi &api, Fixture &fixture) {
        FalconLevel *level = fixture.levelHandle();
        const FalconVec3 at{4.5, 100.0, 4.5};
        require(!api.playerIsSimulated(fixture.playerHandle()), "a client is called simulated");
        require(api.playerRemoveSimulated(fixture.playerHandle()) == 0, "a client was removed as a simulated player");

        FalconPlayer *bot = api.serverSpawnSimulatedPlayer("Bot_1", level, at, 90.0f, FALCON_GAME_MODE_CREATIVE);
        require(bot != nullptr, "the simulated player was refused");
        require(api.playerIsSimulated(bot) == 1, "the simulated player is not called simulated");
        require(std::string(api.playerName(bot)) == "Bot_1", "the simulated player lost its name");
        require(api.playerGameMode(bot) == FALCON_GAME_MODE_CREATIVE, "the simulated player lost its game mode");
        require(api.findPlayer("Bot_1") == bot, "the simulated player is not online");
        // a classic skin with geometry: a client drops the connection over a list entry with an empty one
        uint32_t skinWidth = 0, skinHeight = 0, skinLength = 0;
        api.playerSkinImage(bot, &skinWidth, &skinHeight, &skinLength);
        require(skinWidth == 64 && skinHeight == 64 && skinLength == 64 * 64 * 4, "the simulated player has no skin");
        const SerializedSkin &skin = fixture.owner.getPlayerByName("Bot_1")->getSkin();
        require(!skin.mSkinResourcePatch.empty() && skin.mGeometryData == "{}" && !skin.mSkinId.empty(),
                "the simulated player's skin has no geometry");

        // a name already online, whatever its case, an empty or control name, a place outside the world
        require(api.serverSpawnSimulatedPlayer("bot_1", level, at, 0.0f, FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a second player took a name already online");
        require(api.serverSpawnSimulatedPlayer("tester", level, at, 0.0f, FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a simulated player took a client's name");
        require(api.serverSpawnSimulatedPlayer("", level, at, 0.0f, FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "an empty name was taken");
        require(api.serverSpawnSimulatedPlayer("a\nb", level, at, 0.0f, FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a name with a line break was taken");
        require(api.serverSpawnSimulatedPlayer(std::string(33, 'x').c_str(), level, at, 0.0f,
                                               FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a name longer than 32 was taken");
        require(api.serverSpawnSimulatedPlayer("Bot_2", level, FalconVec3{0.0, 100000.0, 0.0}, 0.0f,
                                               FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a place above the world was taken");
        require(api.serverSpawnSimulatedPlayer("Bot_2", level, at, 0.0f, 3u) == nullptr,
                "an unknown game mode was taken");
        require(api.serverSpawnSimulatedPlayer("Bot_2", nullptr, at, 0.0f, FALCON_GAME_MODE_SURVIVAL) == nullptr,
                "a missing level was taken");

        // no cap over time: a tick takes a bounded number of spawns, the next tick takes more
        std::vector<FalconPlayer *> crowd;
        for (int index = 0; index < 250; index++) {
            const std::string name = "Crowd_" + std::to_string(index);
            FalconPlayer *extra = api.serverSpawnSimulatedPlayer(name.c_str(), level, at, 0.0f,
                                                                FALCON_GAME_MODE_SURVIVAL);
            if (extra == nullptr) {
                ServerTickProbe::reserveSpawns(fixture.owner);
                extra = api.serverSpawnSimulatedPlayer(name.c_str(), level, at, 0.0f, FALCON_GAME_MODE_SURVIVAL);
            }
            require(extra != nullptr, "a simulated player past 200 was refused");
            crowd.push_back(extra);
        }
        for (FalconPlayer *extra: crowd)
            api.playerRemoveSimulated(extra);
        require(api.playerRemoveSimulated(bot) == 1, "the simulated player was not removed");
        // it leaves at the end of the tick, as a disconnect
        require(api.findPlayer("Bot_1") == bot, "the simulated player left before the end of the tick");
        ServerTickProbe::removeSimulated(fixture.owner);
        require(api.findPlayer("Bot_1") == nullptr, "the simulated player is still online");
    }

    void pluginResourcePacks(const FalconServerApi &api, Fixture &fixture) {
        constexpr char uuid[] = "a3d60853-adde-4a23-a8a9-5e50aa433a77";
        ZipWriter writer;
        writer.addFile("manifest.json", R"({"header":{"uuid":"a3d60853-adde-4a23-a8a9-5e50aa433a77","version":[1,2,3],"name":"Fixture"}})");
        const std::string archive = writer.finish();
        const FalconResourcePackDescriptor good{archive.data(), (uint32_t) archive.size(), "fixture-key"};
        LoadedPlugin plugin;
        plugin.mDescription.mName = "resource-fixture";
        auto *handle = PluginManager::toHandle(plugin);
        require(api.resourcePacksReplace(handle, &good, 1, 1) == 1, "valid plugin resource pack was rejected");
        auto &packs = fixture.owner.getResourcePacks();
        const auto held = packs.getOffer(false);
        const auto *pack = held->findById(uuid);
        require(held->mRequired && pack != nullptr && pack->mVersion == "1.2.3" && pack->mData == archive
                && pack->mContentKey == "fixture-key", "plugin resource pack was not published to the offer");

        const FalconResourcePackDescriptor invalid{"bad", 3, nullptr};
        require(api.resourcePacksReplace(handle, &invalid, 1, 0) == 0, "invalid pack was accepted");
        require(packs.getOffer(false) == held, "a rejected replacement changed the active offer");
        require(api.resourcePacksReplace(handle, nullptr, 0, 0) == 1, "plugin pack was not removed");
        require(packs.getOffer(false)->findById(uuid) == nullptr && !packs.getOffer(false)->mRequired,
                "removed plugin pack stayed in new offers");
        require(held->findById(uuid) == pack && held->mRequired, "a replacement changed an in-flight offer");
    }

    void playerCompatibility(const FalconServerApi &api, Fixture &fixture) {
        require(api.playerSetNameTag(fixture.playerHandle(), "New tag") == 1, "the name tag was refused");
        require(fixture.player->getName() == "Tester", "the name tag changed the login identity");
        const EntityDataMap metadata = ServerTickProbe::playerMetadata(fixture.owner, *fixture.player);
        const auto tag = std::find_if(metadata.mEntries.begin(), metadata.mEntries.end(), [](const auto &entry) {
            return entry.mId == 4 && entry.mFormat == EntityDataFormat::String;
        });
        require(tag != metadata.mEntries.end() && tag->mStringValue == "New tag", "the tag was not in spawn metadata");

        LoadedPlugin plugin;
        plugin.mEnabled = true;
        std::vector<uint32_t> packets;
        const auto send = api.subscribe(
                PluginManager::toHandle(plugin), FALCON_EVENT_DATA_PACKET_SEND, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const uint32_t id = PluginServerApi::get().eventPacketId(event);
                    if (id == (uint32_t) MinecraftPacketIds::ModalFormRequest
                        || id == (uint32_t) MinecraftPacketIds::ClientboundCloseForm)
                        static_cast<std::vector<uint32_t> *>(data)->push_back(id);
                }, &packets);
        std::vector<uint32_t> cancelled;
        const auto response = api.subscribe(
                PluginManager::toHandle(plugin), FALCON_EVENT_PLAYER_FORM_RESPONSE, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const auto &api = PluginServerApi::get();
                    if (api.eventState(event))
                        static_cast<std::vector<uint32_t> *>(data)->push_back(api.eventFormId(event));
                }, &cancelled);
        const auto first = api.playerSendForm(fixture.playerHandle(), "{}");
        const int close = api.playerCloseForms(fixture.playerHandle());
        const auto second = api.playerSendForm(fixture.playerHandle(), "{}");
        ServerTickProbe::flushPostedTasks(fixture.owner);
        api.unsubscribe(send);
        api.unsubscribe(response);
        require(first != 0 && second != 0 && close == 1, "a queued form operation was refused");
        require(packets == std::vector<uint32_t>{(uint32_t) MinecraftPacketIds::ClientboundCloseForm,
                                                  (uint32_t) MinecraftPacketIds::ModalFormRequest},
                "a form discarded before close reached the client");
        require(cancelled == std::vector<uint32_t>{first}, "the discarded form did not receive cancellation");
    }

    void permissionGroups(const FalconServerApi &api, Fixture &fixture) {
        auto &permissions = fixture.owner.getPluginManager().getPermissions();
        require(permissions.updateGroups({"create", "member"}), "could not create member group");
        require(permissions.updateGroups({"create", "moderator"}), "could not create moderator group");
        require(permissions.updateGroups({"default", "member"}), "could not set the default group");
        require(permissions.updateGroups({"set", "member", "test.read", "true"}), "could not set a default node");
        require(permissions.updateGroups({"inherit", "moderator", "member"}), "could not inherit the member group");
        require(!permissions.updateGroups({"inherit", "member", "moderator"}), "an inheritance cycle was accepted");
        require(permissions.updateGroups({"set", "moderator", "falcon.command.weather", "true"}),
                "could not set a command node");
        require(permissions.updateGroups({"set", "moderator", "falcon.command.permissiongroup", "true"}),
                "could not record a console command node");
        require(permissions.updateGroups({"assign", "12345", "moderator"}), "could not assign a player");
        require(api.playerHasPermission(fixture.playerHandle(), "test.read"), "default group was ignored");
        require(api.playerPermissionOverride(fixture.playerHandle(), "test.read") == 1, "no explicit group grant");
        require(api.playerPermissionOverride(fixture.playerHandle(), "test.unknown") == 0, "a missing node was explicit");

        // a group grants game commands, never server management such as kick
        const auto *weather = fixture.owner.getCommands().getCommand("weather");
        const auto *admin = fixture.owner.getCommands().getCommand("permissiongroup");
        require(weather != nullptr && admin != nullptr, "the test commands were not registered");
        PlayerCommandOrigin sender(fixture.owner, *fixture.player, CommandOriginData{});
        require(!sender.canExecuteCommand(*weather), "an unassigned player received a group command");
        fixture.player->setXuid("12345");
        fixture.player->setName("Renamed");
        PluginPermissions reloaded;
        require(reloaded.commandPermission(*fixture.player, *weather) == true, "the XUID assignment was not saved");
        require(api.playerHasPermission(fixture.playerHandle(), "test.read"), "inherited plugin node was ignored");
        LoadedPlugin plugin;
        permissions.setPermission(plugin, *fixture.player, "test.read", false);
        require(!api.playerHasPermission(fixture.playerHandle(), "test.read"), "a plugin denial was ignored");
        require(api.playerPermissionOverride(fixture.playerHandle(), "test.read") == -1, "no explicit plugin denial");
        permissions.clearPlugin(plugin);
        require(api.playerHasPermission(fixture.playerHandle(), "test.read"), "the inherited node was not restored");
        require(permissions.registerPermission("test.legacy", FALCON_PERMISSION_DEFAULT_TRUE),
                "an existing plugin permission default could not be registered");
        require(api.playerHasPermission(fixture.playerHandle(), "test.legacy"), "the plugin default was ignored");
        require(sender.canExecuteCommand(*weather) && !sender.canExecuteCommand(*admin),
                "the group did not grant exactly the permitted command level");
        ExecuteCommandOrigin chained(sender, nullptr, Vector3f(), Vector3f(), fixture.level);
        require(chained.canExecuteCommand(*weather) && !chained.canExecuteCommand(*admin),
                "execute did not preserve the source command permissions");
        require(permissions.updateGroups({"set", "member", "falcon.command.weather", "false"}),
                "could not set an inherited denial");
        fixture.player->setOp(true);
        require(api.playerPermissionOverride(fixture.playerHandle(), "test.unknown") == 0, "operator fallback was explicit");
        require(api.playerPermissionOverride(fixture.playerHandle(), "falcon.command.weather") == -1, "group denial was lost");
        require(!sender.canExecuteCommand(*weather),
                "an inherited denial did not take precedence over operator access");
        fixture.player->setOp(false);

        // an exact node beats a wildcard denial; the wildcard still covers the rest
        require(permissions.updateGroups({"unset", "member", "falcon.command.weather"}),
                "could not clear the inherited denial");
        require(permissions.updateGroups({"set", "moderator", "falcon.command.weather.*", "false"}),
                "could not set a wildcard denial");
        require(api.playerPermissionOverride(fixture.playerHandle(), "falcon.command.weather") == 1,
                "an exact node did not beat a wildcard denial");
        require(api.playerPermissionOverride(fixture.playerHandle(), "falcon.command.weather.other") == -1,
                "a wildcard denial did not cover the other nodes");

        // a falcon.level node raises the rank without the operator flag
        require(permissions.updateGroups({"create", "builder"}), "could not create a level group");
        require(permissions.updateGroups({"set", "builder", "falcon.level.gamedirectors", "true"}),
                "could not set a level node");
        require(permissions.updateGroups({"assign", "12345", "builder"}), "could not assign the level group");
        const auto *gamemode = fixture.owner.getCommands().getCommand("gamemode");
        require(gamemode != nullptr, "the gamemode command was not registered");
        require(sender.canExecuteCommand(*gamemode), "a level node did not raise the rank");
        require(!sender.canExecuteCommand(*admin), "a level node granted a console command");
        fixture.player->setXuid("");
        fixture.player->setName("Tester");
    }

    void hitKnockback(const FalconServerApi &api, Fixture &fixture) {
        NetworkIdentifier id("victim", 7002);
        ServerPlayer victim(id, 7002);
        victim.getAttributes() = ActorAttributes::createPlayerDefaults();
        victim.moveToLevel(*fixture.level);
        victim.setLoginState(ServerPlayer::LoginState::Spawned);
        victim.getInventoryManager().attach(&victim, &fixture.owner);
        victim.setPosition(Vector3f(2.5f, 100.0f, 4.5f));
        ServerPlayer &attacker = *fixture.player;
        auto source = ActorDamageSource::attack("death.attack.player", "Victim", attacker, attacker.getName(),
                                                attacker.getPosition());
        source.withKnockbackLevel(1.0f);

        LoadedPlugin listener;
        listener.mDescription.mName = "Knockback";
        listener.mEnabled = true;
        enum class Action { Read, Override, Cancel };
        Action action = Action::Read;
        const uint64_t subscription = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_ENTITY_DAMAGE, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const auto &api = PluginServerApi::get();
                    const Action mode = *static_cast<Action *>(data);
                    float horizontal = 0.0f, vertical = 0.0f;
                    if (!api.eventKnockback(event, &horizontal, &vertical) || mode == Action::Read)
                        return;
                    api.eventSetKnockback(event, horizontal, vertical);
                    if (mode == Action::Cancel)
                        api.eventSetCancelled(event, 1);
                },
                &action);
        const auto hit = [&](Action mode) {
            action = mode;
            victim.setMotion(Vector3f());
            victim.setNoDamageTicks(0);
            return fixture.owner.hurt(victim, 1.0f, source);
        };
        require(hit(Action::Read) == DamageResult::Dealt, "the sprint hit failed");
        const Vector3f sprint = victim.getMotion();
        require(std::hypot(sprint.x, sprint.z) > 0.4f, "reading knockback removed the sprint bonus");
        require(hit(Action::Override) == DamageResult::Dealt, "the custom hit failed");
        const Vector3f custom = victim.getMotion();
        require(std::fabs(std::hypot(custom.x, custom.z) - 0.4f) < 1e-5f && custom.y == 0.4f,
                "explicit default strengths kept the sprint bonus");
        require(hit(Action::Read) == DamageResult::Dealt && victim.getMotion() == sprint,
                "a second hit in the same tick inherited the override");
        action = Action::Override;
        int damageEvents = 0;
        auto &damage = fixture.owner.getEventBus().before().mActorDamage;
        const auto counter = damage.subscribe([&](ActorDamageBeforeEvent &) { ++damageEvents; });
        require(fixture.owner.hurt(victim, 1.0f, source) == DamageResult::Ignored,
                "an equal hit during immunity landed");
        victim.setMotion(Vector3f());
        victim.knockBack(1.0f, 0.0f, 0.7f);
        require(victim.getMotion().x == 0.7f, "a hit during immunity changed the next push");
        require(fixture.owner.hurt(victim, 0.5f, source) == DamageResult::Ignored && damageEvents == 0,
                "immune hits reached damage listeners");
        require(fixture.owner.hurt(victim, 2.0f, source) == DamageResult::Dealt && damageEvents == 1,
                "the stronger hit did not reach damage listeners exactly once");
        damage.unsubscribe(counter);
        require(hit(Action::Cancel) == DamageResult::Ignored && victim.getMotion() == Vector3f(),
                "a cancelled hit pushed the victim");
        require(hit(Action::Read) == DamageResult::Dealt && victim.getMotion() == sprint,
                "a cancelled hit left an override behind");
        api.unsubscribe(subscription);
    }

    struct DeathProbe {
        uint32_t drops = 0;
        std::string firstDrop;
        int keptByRule = -1;
    };

    void deathHandler(FalconEvent *event, void *userData) {
        const FalconServerApi &api = PluginServerApi::get();
        auto &probe = *static_cast<DeathProbe *>(userData);
        probe.drops = api.eventDropCount(event);
        FalconItem *first = api.eventDropAt(event, 0);
        probe.firstDrop = first == nullptr ? "" : api.itemIdentifier(first);
        probe.keptByRule = api.eventKeepInventory(event);
        api.eventSetKeepInventory(event, 1);
    }

    // a plugin reads what an item or a block type is, and what an event drops, and changes it
    void dropsAndTypes(const FalconServerApi &api, Fixture &fixture) {
        FalconItemInfo sword{};
        require(api.serverItemInfo("minecraft:diamond_sword", &sword) == 1, "the sword has no info");
        require(sword.maxStackSize == 1 && sword.maxDurability == 1561 && sword.toolType == 1 && sword.toolTier == 6
                        && sword.attackDamage == 7 && std::string(sword.name) == "Diamond Sword",
                "the sword's info is wrong");
        FalconItemInfo apple{};
        require(api.serverItemInfo("apple", &apple) == 1 && apple.nutrition == 4, "the apple is not food");
        FalconBlockInfo stone{};
        require(api.serverBlockInfo("minecraft:stone", &stone) == 1 && stone.hardness == 1.5f && stone.toolType == 3
                        && stone.solid == 1,
                "the stone's info is wrong");
        require(api.serverItemInfo("minecraft:not_an_item", &apple) == 0
                        && api.serverBlockInfo("minecraft:not_a_block", &stone) == 0,
                "an unknown type has info");

        require(api.levelSetBlock(fixture.levelHandle(), FalconBlockPos{5, 101, 5}, "minecraft:chest", "{}") == 1,
                "the chest was not placed");
        require(api.levelContainerSize(fixture.levelHandle(), FalconBlockPos{5, 101, 5}) == 27,
                "a chest a plugin placed holds nothing");

        std::vector<ItemStack> drops;
        int32_t experience = 3;
        HitKnockback knockback;
        PluginEvent synthetic;
        synthetic.mDrops = &drops;
        synthetic.mExperience = &experience;
        synthetic.mKnockback = &knockback;
        FalconEvent *event = reinterpret_cast<FalconEvent *>(&synthetic);
        FalconItem *diamonds = api.itemCreate("minecraft:diamond", 2);
        FalconItem *set[] = {diamonds, nullptr};
        api.eventSetDrops(event, set, 2);
        api.itemDestroy(diamonds);
        require(api.eventDropCount(event) == 1 && api.itemCount(api.eventDropAt(event, 0)) == 2, "the drops were not set");
        api.eventSetExperience(event, -5);
        require(api.eventExperience(event) == 0, "the experience went below zero");
        float readHorizontal = 0.0f, readVertical = 0.0f;
        synthetic.mMonitor = true;
        api.eventSetKnockback(event, 0.4f, 0.4f);
        synthetic.mMonitor = false;
        api.eventSetKnockback(event, std::numeric_limits<float>::quiet_NaN(), 0.4f);
        require(!knockback.mOverridden, "a monitor or invalid input overrode knockback");
        api.eventSetKnockback(event, 1.0f, 0.2f);
        require(api.eventKnockback(event, &readHorizontal, &readVertical) == 1 && readHorizontal == 1.0f
                        && readVertical == 0.2f,
                "the knockback was not set");
        PluginEvent none;
        require(api.eventKnockback(reinterpret_cast<FalconEvent *>(&none), &readHorizontal, &readVertical) == 0
                        && api.eventDropCount(reinterpret_cast<FalconEvent *>(&none)) == 0,
                "an event without them carries drops or a push");

        LoadedPlugin listener;
        listener.mDescription.mName = "Keeper";
        listener.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(listener);
        DeathProbe probe;
        const uint64_t id = api.subscribe(handle, FALCON_EVENT_PLAYER_DEATH, FALCON_PRIORITY_NORMAL, 0, &deathHandler,
                                          &probe);
        fixture.player->getInventory().clear();
        FalconItem *emeralds = api.itemCreate("minecraft:emerald", 7);
        api.playerSetInventoryItem(fixture.playerHandle(), 4, emeralds);
        api.itemDestroy(emeralds);
        // an earlier check killed the player and turned keepInventory on: they live again, and the rule drops
        require(api.levelSetGameRule(fixture.levelHandle(), "keepinventory", "false") == 1, "keepinventory stayed on");
        fixture.player->setDead(false);
        fixture.player->setHealth(20.0f);
        fixture.owner.killPlayer(*fixture.player, "death.attack.generic", {"Tester"});
        api.unsubscribe(id);
        require(probe.keptByRule == 0, "the event did not follow the keepInventory rule");
        require(probe.drops == 1 && probe.firstDrop == "minecraft:emerald", "the death did not show what would drop");
        FalconItem *kept = api.playerInventoryItem(fixture.playerHandle(), 4);
        require(kept != nullptr && std::string(api.itemIdentifier(kept)) == "minecraft:emerald" && api.itemCount(kept) == 7,
                "the kept inventory was not given back");
        api.itemDestroy(kept);
    }

    void eventChanges(const FalconServerApi &api, Fixture &fixture) {
        PluginEvent value;
        auto *event = reinterpret_cast<FalconEvent *>(&value);
        value.mType = FALCON_EVENT_PLAYER_LOGIN_ATTEMPT;
        api.eventSetAmount(event, 1.0);
        require(api.eventState(event) == 1, "an authentication requirement was invisible to the next handler");
        api.eventSetAmount(event, 0.0);
        require(api.eventAmount(event) == 1.0, "a later handler waived authentication");

        value.mType = FALCON_EVENT_ENTITY_PRE_EXPLODE;
        api.eventSetData(event, R"({"breakBlocks":false,"fireChance":0.5})");
        require(!api.eventState(event) && api.eventPreviousAmount(event) == 0.5,
                "the explosion getters did not reflect the new options");

        value.mType = FALCON_EVENT_PLAYER_CHANGE_SKIN;
        value.mCustomData = R"([["a","","","",""],["b","","","",""]])";
        api.eventSetData(event, R"(["c","","","",""])");
        require(value.mCustomData == R"([["a","","","",""],["c","","","",""]])",
                "replacing the skin hid the original");
        api.eventSetData(event, R"([["x","","","",""],["d","","","",""]])");
        require(value.mCustomData == R"([["a","","","",""],["d","","","",""]])",
                "the skin pair did not preserve the current skin");

        LoadedPlugin listener;
        listener.mDescription.mName = "Subject";
        listener.mEnabled = true;
        int calls = 0;
        const auto token = api.subscribe(PluginManager::toHandle(listener), FALCON_EVENT_PLUGIN_ENABLE,
                                         FALCON_PRIORITY_NORMAL, 0, [](FalconEvent *, void *data) {
                                             ++*static_cast<int *>(data);
                                         }, &calls);
        value.mType = FALCON_EVENT_PLUGIN_ENABLE;
        value.mSubjectPlugin = &listener;
        fixture.owner.getPluginManager().dispatch(value);
        require(calls == 0, "a plugin received its own enable event");
        value.mSubjectPlugin = nullptr;
        fixture.owner.getPluginManager().dispatch(value);
        api.unsubscribe(token);
        require(calls == 1, "an unrelated enable event was lost");

        std::vector<ItemStack> drops;
        value.mType = FALCON_EVENT_PLAYER_DEATH;
        value.mDrops = &drops;
        api.eventSetDrops(event, nullptr, 0);
        require(value.mDropsReplaced && drops.empty(), "an explicit empty drop list was treated as no edit");
    }

    void countTeleports(FalconEvent *event, void *userData) {
        (void) event;
        ++*static_cast<int *>(userData);
    }

    // an entity its plugin draws: Falcon sends nothing for it and leaves it where it is put, hits still find it
    void pluginDrawnEntities(const FalconServerApi &api, Fixture &fixture) {
        LoadedPlugin painter;
        painter.mDescription.mName = "Painter";
        painter.mEnabled = true;
        FalconPlugin *handle = PluginManager::toHandle(painter);
        FalconCustomEntityDescriptor descriptor{};
        descriptor.identifier = "painter:ghost";
        descriptor.width = 0.6f;
        descriptor.height = 1.8f;
        require(api.registerCustomEntity(handle, &descriptor) == 1, "the custom entity was refused");

        FalconEntity *ghost = api.levelSpawnEntity(fixture.levelHandle(), "painter:ghost", FalconVec3{4.5, 110.0, 4.5});
        require(ghost != nullptr, "the custom entity did not spawn");
        auto *actor = dynamic_cast<PluginActor *>(reinterpret_cast<Actor *>(ghost));
        require(actor != nullptr, "the custom entity is not a plugin actor");
        fixture.player->rememberSentChunk(ChunkStreamHandler::packChunk(0, 0));
        LevelChunk *chunk = fixture.level->peekChunkPtr(0, 0);
        require(chunk != nullptr, "the fixture's chunk is gone");
        chunk->setPopulated(true);
        const bool seenBefore = fixture.owner.canPlayerSeeActor(*fixture.player, *actor);

        require(api.entitySetPluginDrawn(api.playerEntity(fixture.playerHandle()), 1) == 0,
                "a player was handed to a plugin to draw");
        require(api.entitySetPluginDrawn(ghost, 1) == 1 && api.entityIsPluginDrawn(ghost) == 1,
                "the custom entity is not drawn by its plugin");
        require(seenBefore, "the custom entity was not shown before its plugin drew it");
        require(!fixture.owner.canPlayerSeeActor(*fixture.player, *actor), "Falcon still shows an entity its plugin draws");

        for (int tick = 0; tick < 5; ++tick)
            actor->tick(fixture.owner);
        require(actor->getPosition().y == 110.0f, "an entity its plugin draws fell on its own");

        int teleports = 0;
        const uint64_t id = api.subscribe(handle, FALCON_EVENT_ENTITY_TELEPORT, FALCON_PRIORITY_NORMAL, 0,
                                          &countTeleports, &teleports);
        api.entityTeleport(ghost, nullptr, FalconVec3{8.5, 110.0, 8.5});
        api.unsubscribe(id);
        require(teleports == 0 && actor->getPosition().x == 8.5f, "moving a drawn entity was taken for a teleport");

        require(api.entitySetSize(ghost, 3.0f, 2.0f) == 1, "the size was refused");
        require(api.entityWidth(ghost) == 3.0f && api.entityHeight(ghost) == 2.0f,
                "geometry did not reflect the custom entity's new collision size");
        require(api.entitySetSize(ghost, -1.0f, 2.0f) == 0 && api.entitySetSize(ghost, std::nanf(""), 1.0f) == 0,
                "a broken size was accepted");
        require(actor->getSize().mWidth == 3.0f && actor->getSize().mHeight == 2.0f, "the size did not apply");
        // only a box three wide reaches across to x 10
        FalconEntity *found[4] = {};
        bool reached = false;
        const uint32_t count = api.levelEntitiesInBox(fixture.levelHandle(), FalconVec3{9.9, 110.0, 8.0},
                                                      FalconVec3{10.5, 111.0, 9.0}, found, 4);
        for (uint32_t index = 0; index < count && index < 4; ++index)
            reached = reached || found[index] == ghost;
        require(reached, "the entity's new box is not found");

        PluginActor reloaded(9001, "painter:ghost");
        reloaded.loadNbt(actor->saveNbt());
        require(reloaded.isDrawnByPlugin() && reloaded.getSize().mWidth == 3.0f,
                "a saved entity forgot it is drawn by its plugin");
        require(api.entitySetPluginDrawn(ghost, 0) == 1 && api.entityIsPluginDrawn(ghost) == 0,
                "Falcon did not take the drawing back");

        // a box of no size is one too: the text over a shop is not to be hit
        require(api.entitySetSize(ghost, 0.0f, 0.0f) == 1 && api.entityWidth(ghost) == 0.0f
                        && api.entityHeight(ghost) == 0.0f,
                "a size of zero gave the entity the size of its type");
        PluginActor point(9002, "painter:ghost");
        point.loadNbt(actor->saveNbt());
        require(point.getSize().mWidth == 0.0f && point.getSize().mHeight == 0.0f, "a saved size of zero was lost");
        descriptor.identifier = "painter:text";
        descriptor.width = 0.0f;
        descriptor.height = 0.0f;
        require(api.registerCustomEntity(handle, &descriptor) == 1, "a custom entity without a box was refused");
        const PluginActor text(9003, "painter:text");
        require(text.getSize().mWidth < 0.01f && text.getSize().mHeight < 0.01f,
                "a custom entity registered without a box has the default one");

        // the components of its kind, as the entity file of a pack gives them, are there from the spawn on
        const std::string components = R"({
            "minecraft:health": {"value": 60, "max": 80},
            "minecraft:collision_box": {"width": 2, "height": 1},
            "minecraft:scale": {"value": 1.5},
            "minecraft:type_family": {"family": ["boss"]},
            "minecraft:movement": {"value": 0.4}
        })";
        FalconCustomEntityDescriptorV2 boss{};
        boss.entity.identifier = "painter:boss";
        boss.entity.width = 0.6f;
        boss.entity.height = 1.8f;
        boss.components = components.data();
        boss.componentsSize = (uint32_t) components.size();
        require(api.registerCustomEntityWithComponents(handle, &boss) == 1, "an entity with components was refused");
        FalconEntity *spawned = api.levelSpawnEntity(fixture.levelHandle(), "painter:boss", FalconVec3{4.5, 110.0, 4.5});
        require(spawned != nullptr, "the entity with components did not spawn");
        require(api.entityHealth(spawned) == 60.0f && api.entityMaxHealth(spawned) == 80.0f,
                "the entity did not spawn with the health of its components");
        require(api.entityWidth(spawned) == 3.0f && api.entityHeight(spawned) == 1.5f,
                "the entity does not have the scaled box of its components");
        require(api.entityHasComponent(spawned, "minecraft:movement") == 1
                        && api.entityOwnComponentCount(spawned) == 0,
                "a component of the kind is missing, or counts as one of this entity alone");
        const auto *named = dynamic_cast<const MobActor *>(reinterpret_cast<Actor *>(spawned));
        require(named != nullptr && named->getComponent("minecraft:type_family") != nullptr,
                "the entity has no family");
        // another setting of the api still has the last word
        require(api.entitySetSize(spawned, 0.5f, 0.25f) == 1 && api.entityWidth(spawned) == 0.5f,
                "the size of one entity did not go over its components");

        boss.entity.identifier = "painter:broken";
        const std::string broken = "[1, 2]";
        boss.components = broken.data();
        boss.componentsSize = (uint32_t) broken.size();
        require(api.registerCustomEntityWithComponents(handle, &boss) == 0, "a list passed as components");
        boss.components = nullptr;
        require(api.registerCustomEntityWithComponents(handle, &boss) == 0, "missing components passed");
        boss.componentsSize = 0;
        require(api.registerCustomEntityWithComponents(handle, &boss) == 1,
                "an entity without components was refused once it could have some");

        require(api.levelSetBlock(fixture.levelHandle(), FalconBlockPos{6, 101, 6}, "minecraft:stone", "{}") == 1,
                "the stone was not placed");
        FalconBox boxes[8] = {};
        const uint32_t boxCount = api.levelCollisionBoxes(fixture.levelHandle(), FalconVec3{5.5, 100.5, 5.5},
                                                          FalconVec3{7.5, 102.5, 7.5}, boxes, 8);
        bool stone = false;
        for (uint32_t index = 0; index < boxCount && index < 8; ++index)
            stone = stone
                    || (boxes[index].min.x == 6.0 && boxes[index].min.y == 101.0 && boxes[index].min.z == 6.0
                        && boxes[index].max.x == 7.0 && boxes[index].max.y == 102.0 && boxes[index].max.z == 7.0);
        require(stone, "the stone's box is not among " + std::to_string(boxCount));
        require(api.levelCollisionBoxes(fixture.levelHandle(), FalconVec3{5.5, 100.5, 5.5}, FalconVec3{7.5, 102.5, 7.5},
                                        nullptr, 0)
                        == boxCount,
                "counting the boxes gave another number");

        require(api.playerHasChunk(fixture.playerHandle(), 0, 0) == 1, "the sent chunk is not held");
        require(api.playerHasChunk(fixture.playerHandle(), 5, 5) == 0, "an unsent chunk is held");

        FalconItem *sword = api.itemCreate("minecraft:diamond_sword", 1);
        FalconItem *stoneItem = api.itemCreate("minecraft:stone", 1);
        int32_t swordBlock = -1;
        int32_t stoneBlock = 0;
        const int32_t swordId = api.itemNetworkId(sword, &swordBlock);
        const int32_t stoneId = api.itemNetworkId(stoneItem, &stoneBlock);
        require(swordId != 0 && swordBlock == 0, "the sword has no network id, or a block");
        require(stoneId != 0 && stoneId != swordId && stoneBlock != 0, "the stone item has no block network id");
        require(api.itemNetworkId(nullptr, nullptr) == 0, "no item has a network id");
        api.itemDestroy(sword);
        api.itemDestroy(stoneItem);
        api.entityRemove(ghost);
    }

    // the functions that reach what scripts reach, on the fixture's one chunk
    void scriptParity(const FalconServerApi &api, Fixture &fixture) {
        FalconLevel *level = fixture.levelHandle();
        const FalconBlockPos low{8, 110, 8};
        const FalconBlockPos high{10, 112, 10};
        require(api.levelFillBlocks(level, low, high, "stone", nullptr, nullptr) == 27,
                "the fill did not set 27 blocks");
        const char *const stoneName[] = {"stone"};
        FalconBlockFilter stone{sizeof(FalconBlockFilter), stoneName, 1, nullptr, 0, 0};
        require(api.levelGetBlocks(level, low, high, &stone, nullptr, 0) == 27, "the stone filter missed blocks");
        FalconBlockFilter notStone = stone;
        notStone.exclude = 1;
        require(api.levelGetBlocks(level, low, high, &notStone, nullptr, 0) == 0, "the exclude filter kept stone");
        require(api.levelFillBlocks(level, low, high, "minecraft:glass", nullptr, &stone) == 27,
                "the replace fill missed blocks");
        require(api.levelFillBlocks(level, low, high, "nothing", nullptr, nullptr) == -1, "an unknown block was set");
        require(api.levelFillBlocks(level, FalconBlockPos{8, 110, 8}, FalconBlockPos{40, 110, 8}, "stone", nullptr,
                                    nullptr)
                        == -1,
                "a fill reached an unloaded chunk");
        require(api.levelCloneBlocks(level, low, high, FalconBlockPos{9, 110, 9}, FALCON_CLONE_COPY, nullptr) == 0,
                "an overlapping copy was made");
        require(api.levelCloneBlocks(level, low, high, FalconBlockPos{12, 110, 12}, FALCON_CLONE_MOVE, nullptr) == 1,
                "the move was refused");
        const char *const glassName[] = {"glass"};
        const FalconBlockFilter glass{sizeof(FalconBlockFilter), glassName, 1, nullptr, 0, 0};
        require(api.levelGetBlocks(level, FalconBlockPos{12, 110, 12}, FalconBlockPos{14, 112, 14}, &glass, nullptr, 0)
                        == 27,
                "the moved blocks are missing");
        require(api.levelGetBlocks(level, low, high, &glass, nullptr, 0) == 0, "the move left blocks behind");
        FalconBlockPos positions[4] = {};
        require(api.levelGetBlocks(level, FalconBlockPos{12, 110, 12}, FalconBlockPos{14, 112, 14}, &glass, positions,
                                   4)
                                == 27
                        && positions[0].x == 12 && positions[0].y == 110,
                "the positions were not written");
        const int32_t light = api.levelLightLevel(level, FalconBlockPos{1, 120, 1}, 1);
        require(light >= 0 && light <= 15, "the sky light is " + std::to_string(light));
        require(api.levelLightLevel(level, FalconBlockPos{1000, 64, 1000}, 0) == -1, "an unloaded chunk has light");

        require(api.structureSave("test:moved", level, FalconBlockPos{12, 110, 12}, FalconBlockPos{14, 112, 14}, 0, 0)
                        == 1,
                "the structure was not saved");
        require(api.structureSave("test:moved", level, low, high, 0, 0) == 0, "a taken identifier was saved");
        bool listed = false;
        for (uint32_t index = 0, count = api.structureCount(); index < count; ++index)
            listed = listed || std::string(api.structureId(index)) == "test:moved";
        require(listed, "the structure is not listed");
        require(api.structureDelete("test:moved") == 1 && api.structureDelete("test:moved") == 0,
                "the structure was not deleted once");

        McStructure imported(Vector3i(1, 1, 1));
        const BlockState importedStone("minecraft:stone");
        imported.setBlock(Vector3i(), &importedStone);
        const auto file = imported.serialize();
        const auto *data = reinterpret_cast<const uint8_t *>(file.data());
        const auto length = (uint32_t) file.size();
        require(!api.levelImportStructure(level, "test:import", data, 1, 0)
                && !api.levelImportStructure(level, "bad:name:id", data, length, 0)
                && !api.levelImportStructure(level, "test:import", nullptr, length, 0),
                "invalid structure input was accepted");
        require(api.levelImportStructure(level, "test:import", data, length, 0)
                && !api.levelImportStructure(level, "test:import", data, length, 0),
                "the plugin could not import a file exactly once");
        ServerCommandOrigin origin(&fixture.owner);
        require(fixture.owner.getCommands().dispatch(origin, "structure load test:import 8 110 8")
                && api.levelGetBlocks(level, low, low, &stone, nullptr, 0) == 1,
                "the command could not place the plugin template");
        require(api.levelPlaceStructure(level, "test:import", high, 0, 0, 0, 1.0f)
                && api.levelGetBlocks(level, high, high, &stone, nullptr, 0) == 1
                && api.levelDeleteStructure(level, "test:import")
                && !api.levelPlaceStructure(level, "test:import", high, 0, 0, 0, 1.0f),
                "the imported structure could not be placed and removed");

        FalconItem *rolled[64] = {};
        const uint32_t count = api.lootFromTable("chests/simple_dungeon", nullptr, rolled, 64);
        for (uint32_t index = 0; index < count && index < 64; ++index)
            api.itemDestroy(rolled[index]);
        require(count > 0, "the dungeon chest rolled nothing");
        require(api.lootFromTable("nothing/here", nullptr, rolled, 64) == 0, "an unknown table rolled");

        FalconEntity *body = api.playerEntity(fixture.playerHandle());
        FalconEntityQuery query{};
        query.size = sizeof(FalconEntityQuery);
        query.type = "player";
        query.location = FalconVec3{2.5, 100.0, 2.5};
        query.radius = 2.0;
        FalconEntity *found[4] = {};
        require(api.levelQueryEntities(level, &query, found, 4) == 1 && found[0] == body,
                "the query missed the player");
        query.name = "Somebody";
        require(api.levelQueryEntities(level, &query, found, 4) == 0, "the name filter kept the player");
        query.size = 4;
        require(api.levelQueryEntities(level, &query, found, 4) == 0, "a query of an older size was read");
        require(api.entityState(body, FALCON_ENTITY_STATE_SNEAKING) == 0, "the player sneaks");
        require(api.entityState(body, 42) == -1, "an unknown state was answered");

        FalconItem *sword = api.itemCreate("minecraft:diamond_sword", 1);
        require(api.itemSetFlag(sword, FALCON_ITEM_UNBREAKABLE, 1) == 1 && api.itemFlag(sword, FALCON_ITEM_UNBREAKABLE),
                "the sword is breakable");
        require(api.itemMaxStackSize(sword) == 1 && api.itemMaxDurability(sword) == 1561,
                "the unbreakable sword did not retain its maximum durability");
        require(api.itemSetLockMode(sword, FALCON_ITEM_LOCK_INVENTORY) == 1
                        && api.itemLockMode(sword) == FALCON_ITEM_LOCK_INVENTORY,
                "the lock mode did not stay");
        const char *const blocks[] = {"stone", "minecraft:dirt"};
        require(api.itemSetBlockList(sword, FALCON_ITEM_CAN_DESTROY, blocks, 2) == 1
                        && api.itemBlockListCount(sword, FALCON_ITEM_CAN_DESTROY) == 2
                        && std::string(api.itemBlockListAt(sword, FALCON_ITEM_CAN_DESTROY, 0)) == "minecraft:stone",
                "the can destroy list did not stay");
        const char *const unknown[] = {"nothing"};
        require(api.itemSetBlockList(sword, FALCON_ITEM_CAN_PLACE_ON, unknown, 1) == 0, "an unknown block was listed");
        require(api.itemCanEnchant(sword, 9, 1) == 1 && api.itemCanEnchant(sword, 9, 50) == 0,
                "sharpness was judged wrong");
        require(api.itemSetDyeColor(sword, 0x112233) == 0, "a sword was dyed");
        api.itemDestroy(sword);
        FalconItem *helmet = api.itemCreate("minecraft:leather_helmet", 1);
        require(api.itemSetDyeColor(helmet, 0x112233) == 1 && api.itemDyeColor(helmet) == 0x112233,
                "the helmet colour did not stay");
        require(api.itemSetDyeColor(helmet, -1) == 1 && api.itemDyeColor(helmet) == -1, "the colour was not cleared");
        api.itemDestroy(helmet);

        FalconPlayer *player = fixture.playerHandle();
        require(api.playerSetChatStyle(player, FALCON_CHAT_NAME_PREFIX, "[A] ") == 1
                        && std::string(api.playerChatStyle(player, FALCON_CHAT_NAME_PREFIX)) == "[A] ",
                "the chat prefix did not stay");
        const int32_t total = api.playerExperience(player, FALCON_XP_TOTAL);
        require(api.playerAddExperience(player, 7) == total + 7, "the experience was not added");
        require(api.playerPushFog(player, "minecraft:fog_hell", "test") == 0, "the fog was not pushed");
        require(api.playerPushFog(player, "not an id", nullptr) == -1, "an invalid fog was pushed");
        require(std::string(api.playerPopFog(player, "test")) == "minecraft:fog_hell", "the fog was not popped");
        const FalconHudElement hotbar = FALCON_HUD_HOTBAR;
        require(api.playerSetHudVisible(player, 0, &hotbar, 1) == 1 && api.playerIsHudElementHidden(player, hotbar),
                "the hotbar stayed");
        require(api.playerSetHudVisible(player, 1, nullptr, 0) == 1 && !api.playerIsHudElementHidden(player, hotbar),
                "the hotbar did not come back");
        require(api.playerSetInputPermission(player, FALCON_INPUT_JUMP, 0) == 1
                        && api.playerInputPermission(player, FALCON_INPUT_JUMP) == 0,
                "jumping was not locked");
        require(api.playerInputPermission(player, 3) == -1, "category 3 was answered");
        require(api.playerSetCameraFov(player, 20.0f, 0.0f, FALCON_CAMERA_EASE_LINEAR) == 0, "a fov of 20 was sent");
        require(api.playerShakeCamera(player, 5.0f, 1.0f, FALCON_CAMERA_SHAKE_POSITIONAL) == 0,
                "an intensity of 5 was sent");
    }

    // null, freed and borrowed handles are refused instead of read
    void handleSafety(const FalconServerApi &api, Fixture &fixture) {
        require(api.playerName(nullptr) == nullptr && api.entityHealth(nullptr) == 0.0f
                        && api.levelGetBlock(nullptr, FalconBlockPos{0, 0, 0}) == nullptr,
                "a null handle was read");
        require(api.playerPing(nullptr) == -1 && api.itemIsEmpty(nullptr) == 1, "a refusal returned a real value");

        FalconEntity *zombie = api.levelSpawnEntity(fixture.levelHandle(), "minecraft:zombie", FalconVec3{8.5, 100.0, 8.5});
        require(zombie != nullptr && api.entityIsAlive(zombie) == 1, "the zombie did not spawn");
        fixture.owner.removeActor(reinterpret_cast<Actor *>(zombie)->getUniqueId());
        require(api.entityIsAlive(zombie) == 0 && api.entityHealth(zombie) == 0.0f, "a removed entity was read");
        api.entitySetHealth(zombie, 5.0f);

        FalconEvent *gone = nullptr;
        {
            PluginEvent kept;
            kept.mType = FALCON_EVENT_SERVER_TICK;
            gone = reinterpret_cast<FalconEvent *>(&kept);
            require(api.eventType(gone) == FALCON_EVENT_SERVER_TICK, "a live event was refused");
        }
        require(api.eventType(gone) == 0, "an event was read after its dispatch");

        std::vector<ItemStack> drops{fixture.owner.createItemStack("minecraft:stone", 3)};
        PluginEvent breaking;
        breaking.mDrops = &drops;
        FalconItem *lent = api.eventDropAt(reinterpret_cast<FalconEvent *>(&breaking), 0);
        api.itemDestroy(lent);
        require(drops.size() == 1 && api.itemCount(lent) == 3, "a borrowed drop was freed");
        require(api.itemMaxStackSize(lent) == 64 && api.itemMaxDurability(lent) == 0,
                "the borrowed stone did not report its item limits");
        FalconItem *owned = api.itemCreate("minecraft:stone", 2);
        api.itemSetCount(owned, 0);
        require(api.itemMaxStackSize(owned) == 0 && api.itemMaxDurability(owned) == 0,
                "an empty stack reported item limits");
        api.itemDestroy(owned);
        require(api.itemCount(owned) == 0, "a destroyed item was read");
        require(api.itemMaxStackSize(owned) == 0 && api.itemMaxDurability(owned) == 0,
                "a destroyed item reported item limits");

        // more than the old ring of 32 strings
        const char *first = api.levelName(fixture.levelHandle());
        const std::string expected = first;
        for (int index = 0; index < 100; ++index)
            api.playerName(fixture.playerHandle());
        require(expected == first, "a returned string did not last until the next tick");

        LoadedPlugin worker;
        worker.mDescription.mName = "Worker";
        const char *name = nullptr;
        const char *offThread = "unset";
        std::thread([&] {
            name = api.pluginName(PluginManager::toHandle(worker));
            offThread = api.playerName(fixture.playerHandle());
        }).join();
        require(name != nullptr && std::string(name) == "Worker", "a thread-safe call was refused off the main thread");
        require(offThread == nullptr, "a player was read off the main thread");
    }

    void taskCompletion(void *userData) {
        ++*static_cast<int *>(userData);
    }

    void slowWork(void *) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    void ownedByOnePlugin(FalconEvent *, void *) {}

    // a plugin's async completion runs before it stops, never after; its ids are its own
    void schedulerLifecycle(const FalconServerApi &api, Fixture &fixture) {
        PluginManager &manager = fixture.owner.getPluginManager();
        PluginScheduler &scheduler = manager.getScheduler();
        LoadedPlugin first;
        first.mDescription.mName = "First";
        first.mEnabled = true;
        LoadedPlugin second;
        second.mDescription.mName = "Second";
        second.mEnabled = true;

        int completions = 0;
        require(scheduler.runAsync(first, &slowWork, &taskCompletion, &completions) != 0, "the job was refused");
        require(scheduler.runAsync(first, &slowWork, &taskCompletion, &completions) != 0, "the second job was refused");
        scheduler.stopPlugin(first, true);
        require(completions == 2, "a completion owed to a stopping plugin did not run before it stopped");
        scheduler.tick();
        require(completions == 2, "a completion ran again after its plugin stopped");
        require(scheduler.runAsync(first, &slowWork, &taskCompletion, &completions) == 0
                        && scheduler.schedule(first, &taskCompletion, &completions, 1, 0) == 0,
                "a stopping plugin was given new work");

        const uint64_t task = scheduler.schedule(second, &taskCompletion, &completions, 5, 0);
        require(!scheduler.cancel(task, &first), "a plugin cancelled another plugin's task");
        require(scheduler.cancel(task, &second), "a plugin could not cancel its own task");

        const uint64_t listener = api.subscribe(PluginManager::toHandle(second), FALCON_EVENT_SERVER_TICK,
                                                FALCON_PRIORITY_NORMAL, 0, &ownedByOnePlugin, nullptr);
        require(!manager.unsubscribe(listener, &first), "a plugin removed another plugin's listener");
        require(manager.unsubscribe(listener, &second), "a plugin could not remove its own listener");
    }

    void nativeStartupDiagnostics(const FalconServerApi &server) {
        struct BrokenPlugin : falcon::Plugin {
            BrokenPlugin() {
                throw std::runtime_error("invalid plugin configuration");
            }
        };
        LoadedPlugin plugin;
        auto *handle = PluginManager::toHandle(plugin);
        FalconPluginCallbacks callbacks{};
        static std::string message;
        auto api = server;
        api.log = [](FalconPlugin *, FalconLogLevel severity, const char *text) {
            if (severity == FALCON_LOG_ERROR)
                message = text;
        };

        // An older server may accept the manifest but offer fewer functions than the plugin was built with.
        api.size = (uint32_t) offsetof(FalconServerApi, levelImportStructure);
        require(!falcon::detail::entry<BrokenPlugin>(&api, handle, &callbacks)
                        && message.find(std::to_string(api.size)) != std::string::npos
                        && message.find(std::to_string(sizeof(FalconServerApi))) != std::string::npos,
                "a short server API table did not report both sizes");
        message.clear();
        api.size = server.size;
        require(!falcon::detail::entry<BrokenPlugin>(&api, handle, &callbacks)
                        && message.find("constructor") != std::string::npos
                        && message.find("invalid plugin configuration") != std::string::npos
                        && callbacks.onLoad == nullptr && callbacks.onEnable == nullptr,
                "a failed plugin constructor lost the exception or installed callbacks");
        falcon::detail::gApi = nullptr;
        falcon::detail::gPlugin = nullptr;
    }

    void versionCommand(Fixture &fixture) {
        struct VersionOrigin : ServerCommandOrigin {
            using ServerCommandOrigin::ServerCommandOrigin;
            std::vector<std::string> lines;

            void sendMessage(const std::string &message) override {
                lines.push_back(message);
            }
        };
        const std::string expected = "PluginAPI " + PluginDescription::serverApiVersionText();
        for (const char *name: {"version", "ver", "about"}) {
            VersionOrigin origin(&fixture.owner);
            require(fixture.owner.getCommands().dispatch(origin, name), "version command failed");
            require(std::count(origin.lines.begin(), origin.lines.end(), expected) == 1,
                    "the server version must include the plugin API version once");
        }
    }

    void run() {
        Fixture fixture;
        versionCommand(fixture);
        const FalconServerApi &api = PluginServerApi::get();
        require(api.size == sizeof(FalconServerApi), "the table size is not the header's");
        nativeStartupDiagnostics(api);
        hitKnockback(api, fixture);
        entityGeometry(api, fixture);
        levelHeights(api, fixture);
        customItems(api, fixture);
        customBlockStates(api, fixture);
        customBlockFriction(api);
        wasmCustomItems();
        attributes(api, fixture);
        playerReadings(api, fixture);
        effects(api, fixture);
        soundsAndParticles(api, fixture);
        scoreboard(api, fixture);
        wasmPersonalScoreboard(fixture);
        containers(api, fixture);
        persistentData(api, fixture);
        commands(api, fixture);
        joinAndLeaveMessages(api, fixture);
        recipes(api, fixture);
        world(api, fixture);
        entitiesAndPlayers(api, fixture);
        administration(api, fixture);
        playerAndEntityEvents(api, fixture);
        worldEvents(api, fixture);
        monitorSpawnItems(api, fixture);
        monitorBlockDrops(api, fixture);
        simulatedPlayers(api, fixture);
        uniqueId(api, fixture);
        pluginWindows(api, fixture);
        pluginContainers(api, fixture);
        wasmWindowsAndMetadata(fixture);
        wasmContainers(fixture);
        wasmCommands(PluginServerApi::get(), fixture);
        permissionGroups(api, fixture);
        playerCompatibility(api, fixture);
        pluginResourcePacks(api, fixture);
        eventChanges(api, fixture);
        dropsAndTypes(api, fixture);
        pluginDrawnEntities(api, fixture);
        wasmParityAndTraps(api, fixture);
        wasmPackage108(api, fixture);
        scriptParity(api, fixture);
        handleSafety(api, fixture);
        schedulerLifecycle(api, fixture);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-plugin-api-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        std::cout << "plugin api checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Plugin api regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

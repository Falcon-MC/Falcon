#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Fixture {
        ServerNetworkHandler owner{"Plugin player events", "", 1};
        const FalconServerApi &api = PluginServerApi::get();
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 7001).first->second;
        FalconPlayer *handle = reinterpret_cast<FalconPlayer *>(&player);
        LoadedPlugin listener;
        std::vector<uint64_t> subscriptions;

        Fixture() {
            Level &level = owner.getWorlds().getDefault().getOverworld();
            level.setOwner(&owner);
            level.insertChunk(LevelChunk(0, 0));
            player.moveToLevel(level);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.setPosition(Vector3f(8.5f, 100.0f, 8.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &owner);
            listener.mDescription.mName = "Player events fixture";
            listener.mEnabled = true;
        }

        ~Fixture() {
            for (const uint64_t id: subscriptions)
                api.unsubscribe(id);
        }

        void listen(FalconEventType type, void (*callback)(FalconEvent *, void *), void *data) {
            const uint64_t id = api.subscribe(PluginManager::toHandle(listener), type, FALCON_PRIORITY_NORMAL, 0,
                                              callback, data);
            require(id != 0, "could not subscribe to a player event");
            subscriptions.push_back(id);
        }
    };

    void checkEffects() {
        struct Probe {
            bool cancel = false;
            bool matchedTarget = false;
            std::vector<FalconEffect> before;
            std::vector<FalconEffect> after;
        } probe;
        Fixture fixture;
        FalconEntity *entity = fixture.api.playerEntity(fixture.handle);
        fixture.listen(FALCON_EVENT_ENTITY_EFFECT_ADD, [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            FalconEffect effect{};
            if (api.eventEffect(event, &effect))
                state.before.push_back(effect);
            if (state.cancel)
                api.eventSetCancelled(event, 1);
        }, &probe);
        fixture.listen(FALCON_EVENT_ENTITY_EFFECT_ADD_AFTER, [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            FalconEffect effect{};
            FalconEffect applied{};
            FalconEntity *target = api.eventEntity(event);
            if (api.eventEffect(event, &effect)) {
                state.after.push_back(effect);
                state.matchedTarget = target != nullptr && api.playerEntity(api.eventPlayer(event)) == target
                        && api.entityEffect(target, effect.type, &applied) && applied.duration == effect.duration
                        && applied.amplifier == effect.amplifier && applied.showParticles == effect.showParticles
                        && applied.ambient == effect.ambient;
            }
        }, &probe);

        MobEffectInstance effect;
        effect.mId = MobEffectId::Speed;
        effect.mDuration = 400;
        effect.mInfinite = true;
        effect.mAmplifier = 300;
        effect.mAmbient = true;
        fixture.owner.addEffect(fixture.player, effect);
        require(probe.before.size() == 1 && probe.after.size() == 1 && probe.matchedTarget,
                "server effect did not emit exactly once around application");
        const FalconEffect &before = probe.before.front();
        const FalconEffect &after = probe.after.front();
        require(after.type == FALCON_EFFECT_SPEED && after.duration == FALCON_EFFECT_INFINITE
                        && after.amplifier == 255 && after.showParticles && after.ambient
                        && before.duration == after.duration && before.amplifier == after.amplifier
                        && before.showParticles == after.showParticles && before.ambient == after.ambient,
                "effect event lost normalized duration, amplifier or flags");

        require(fixture.api.entityAddEffect(entity, FALCON_EFFECT_HASTE, 120, 1, 0) == 1
                        && probe.after.size() == 2 && probe.matchedTarget && !probe.after.back().showParticles
                        && !probe.after.back().ambient, "native effect did not report its application");
        require(fixture.api.entityAddEffect(entity, FALCON_EFFECT_HASTE, 60, 1, 0) == 0
                        && probe.before.size() == 2 && probe.after.size() == 2, "inferior effect was reported");
        require(fixture.api.entityAddEffect(entity, FALCON_EFFECT_HASTE, 240, 1, 0) == 1
                        && probe.after.size() == 3 && probe.after.back().duration == 240,
                "effect refresh did not report the new duration");

        probe.cancel = true;
        require(fixture.api.entityAddEffect(entity, FALCON_EFFECT_HASTE, 360, 1, 0) == 0
                        && probe.before.size() == 4 && probe.after.size() == 3,
                "a refused effect refresh produced an outcome");
    }

    void checkInventory() {
        struct Probe {
            bool cancel = false;
            int heldCalls = 0;
            int afterCalls = 0;
            int32_t previousSlot = -1;
            int32_t selectedSlot = -1;
            int32_t reportedSlot = -1;
            std::string held;
            std::vector<std::pair<std::string, std::string>> armor;
        } probe;
        Fixture fixture;
        fixture.listen(FALCON_EVENT_PLAYER_ITEM_HELD, [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            ++state.heldCalls;
            state.reportedSlot = api.eventDestinationSlot(event);
            if (state.cancel)
                api.eventSetCancelled(event, 1);
        }, &probe);
        fixture.listen(FALCON_EVENT_PLAYER_HOTBAR_SLOT_CHANGE, [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            ++state.afterCalls;
            state.previousSlot = (int32_t) api.eventPreviousAmount(event);
            state.selectedSlot = (int32_t) api.eventAmount(event);
            state.held = api.eventBlockName(event);
        }, &probe);
        fixture.listen(FALCON_EVENT_PLAYER_ARMOR_CHANGE, [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            if (api.eventDestinationSlot(event) == FALCON_ARMOR_HEAD)
                state.armor.emplace_back(api.itemIdentifier(api.eventResult(event)),
                                         api.itemIdentifier(api.eventItem(event)));
        }, &probe);

        fixture.player.getInventory().setItem(2, fixture.owner.createItemStack("minecraft:stone", 1));
        probe.cancel = true;
        fixture.api.playerSetSelectedSlot(fixture.handle, 2);
        require(probe.heldCalls == 1 && probe.reportedSlot == 2 && probe.afterCalls == 0
                        && fixture.api.playerSelectedSlot(fixture.handle) == 0, "native hotbar veto was ineffective");
        probe.cancel = false;
        fixture.api.playerSetSelectedSlot(fixture.handle, 2);
        require(probe.heldCalls == 2 && probe.afterCalls == 1 && probe.previousSlot == 0 && probe.selectedSlot == 2
                        && fixture.api.playerSelectedSlot(fixture.handle) == 2 && probe.held == "minecraft:stone",
                "native hotbar payload did not describe the selected slot");
        fixture.api.playerSetSelectedSlot(fixture.handle, 2);
        require(probe.heldCalls == 2 && probe.afterCalls == 1, "same-slot API call emitted hotbar events");

        MobEquipmentPacket packet;
        packet.mContainerId = PlayerInventory::CONTAINER_ID_INVENTORY;
        packet.mHotbarSlot = 3;
        probe.cancel = true;
        InventoryHandler::handleMobEquipment(fixture.owner, fixture.player, packet);
        require(probe.heldCalls == 3 && probe.afterCalls == 1 && fixture.api.playerSelectedSlot(fixture.handle) == 2,
                "client hotbar veto was ineffective");
        probe.cancel = false;
        InventoryHandler::handleMobEquipment(fixture.owner, fixture.player, packet);
        require(probe.heldCalls == 4 && probe.afterCalls == 2 && probe.previousSlot == 2 && probe.selectedSlot == 3
                        && probe.held == "minecraft:air", "client hotbar selection diverged from the native path");

        FalconItem *helmet = fixture.api.itemCreate("minecraft:iron_helmet", 1);
        require(helmet != nullptr, "could not create fixture helmet");
        fixture.api.playerSetArmorItem(fixture.handle, FALCON_ARMOR_HEAD, helmet);
        fixture.api.playerSetArmorItem(fixture.handle, FALCON_ARMOR_HEAD, helmet);
        fixture.api.playerClearInventory(fixture.handle);
        fixture.api.itemDestroy(helmet);
        const std::vector<std::pair<std::string, std::string>> expected{
                {"minecraft:air", "minecraft:iron_helmet"}, {"minecraft:iron_helmet", "minecraft:air"}};
        require(probe.armor == expected, "native armor events did not report the previous and current items");
    }

    void checkFlight() {
        struct Probe {
            bool cancelSwim = false;
            bool cancelFlight = false;
            std::vector<std::pair<FalconEventType, bool>> toggles;
        } probe;
        Fixture fixture;
        const auto record = [](FalconEvent *event, void *data) {
            auto &state = *static_cast<Probe *>(data);
            const auto &api = PluginServerApi::get();
            const FalconEventType type = api.eventType(event);
            state.toggles.emplace_back(type, api.eventState(event) != 0);
            if (type == FALCON_EVENT_PLAYER_TOGGLE_SWIM ? state.cancelSwim : state.cancelFlight)
                api.eventSetCancelled(event, 1);
        };
        fixture.listen(FALCON_EVENT_PLAYER_TOGGLE_FLIGHT, record, &probe);
        fixture.listen(FALCON_EVENT_PLAYER_TOGGLE_SWIM, record, &probe);
        fixture.player.setGameType((int32_t) GameType::Creative);
        fixture.player.getFlags().set(ActorFlag::Swimming, true);
        fixture.player.setSimulatedSwimming(true);
        probe.cancelSwim = true;
        require(!MovementHandler::requestFlight(fixture.owner, fixture.id, fixture.player, true)
                        && !fixture.player.isFlying() && fixture.player.getFlags().get(ActorFlag::Swimming)
                        && fixture.player.isSimulatedSwimming(), "the swim veto did not prevent the flight transition");
        const std::vector<std::pair<FalconEventType, bool>> start{
                {FALCON_EVENT_PLAYER_TOGGLE_FLIGHT, true}, {FALCON_EVENT_PLAYER_TOGGLE_SWIM, false}};
        require(probe.toggles == start, "starting flight did not report the dependent swim transition");

        probe.toggles.clear();
        probe.cancelSwim = false;
        fixture.player.setGameType((int32_t) GameType::Survival);
        fixture.api.playerSetFlying(fixture.handle, 1);
        fixture.api.playerSetFlying(fixture.handle, 1);
        require(probe.toggles == start && fixture.player.isFlying()
                        && !fixture.player.getFlags().get(ActorFlag::Swimming) && !fixture.player.isSimulatedSwimming(),
                "native flight failed to exit swimming or emitted a duplicate");
        probe.cancelFlight = true;
        fixture.api.playerSetFlying(fixture.handle, 0);
        require(fixture.player.isFlying() && probe.toggles.size() == 3
                        && probe.toggles.back() == std::pair{FALCON_EVENT_PLAYER_TOGGLE_FLIGHT, false},
                "native flight stop ignored the veto");

        probe.cancelFlight = false;
        fixture.api.playerSetFlying(fixture.handle, 0);
        probe.toggles.clear();
        probe.cancelSwim = true;
        fixture.player.getFlags().set(ActorFlag::Swimming, true);
        fixture.player.setClientFlag(ActorFlag::Swimming, true);
        fixture.player.setSimulatedSwimming(true);
        fixture.player.setLastChunkPosition(0, 0);
        PlayerAuthInputPacket input;
        input.mPosition = Vector3f(8.5f, 101.62f, 8.5f);
        input.mInputData = {(int32_t) PlayerAuthInputData::StopSwimming};
        MovementHandler::handlePlayerAuthInput(fixture.owner, fixture.id, fixture.player, input);
        require(probe.toggles.size() == 1 && probe.toggles.back() == std::pair{FALCON_EVENT_PLAYER_TOGGLE_SWIM, false}
                        && fixture.player.getFlags().get(ActorFlag::Swimming) && fixture.player.isSimulatedSwimming()
                        && fixture.player.getClientFlags().get(ActorFlag::Swimming),
                "swim veto left server simulation or client state out of sync");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-plugin-player-events-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        checkEffects();
        checkInventory();
        checkFlight();
    } catch (const std::exception &error) {
        std::clog << "Plugin player event regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

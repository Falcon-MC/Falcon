#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool isNear(float value, float expected) {
        return std::fabs(value - expected) < 1.0e-4f;
    }

    void loadPlayer(const std::filesystem::path &pack, const std::string &components,
                    const std::string &groups = "", const std::string &events = "") {
        std::filesystem::create_directories(pack / "entities");
        std::ofstream(pack / "entities" / "player.json")
                << R"({"format_version":"1.21.0","minecraft:entity":{"description":{"identifier":"minecraft:player"},)"
                << "\"components\":{" << components << "},\"component_groups\":{" << groups << "},\"events\":{" << events
                << "}}}";
        BehaviorPack behaviorPack;
        behaviorPack.mPath = pack.string();
        EntityDefinitions::loadPacks({behaviorPack});
    }

    // a behavior pack's player.json sets the attributes of the players
    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Player definition", "", 1);
        const NetworkIdentifier id;

        ServerPlayer vanilla(id, 5001);
        vanilla.initializeAttributes();
        require(vanilla.getHealth() == 20.0f && vanilla.getMaxHealth() == 20.0f, "a vanilla player has 20 health");

        loadPlayer(directory / "pack", R"("minecraft:health":{"value":30,"max":40},"minecraft:movement":{"value":0.2},
                "minecraft:knockback_resistance":{"value":0.5})");
        ServerPlayer player(id, 5002);
        player.initializeAttributes();
        const ActorAttributes &attributes = player.getAttributes();
        require(player.getHealth() == 30.0f && player.getMaxHealth() == 30.0f,
                "the value of the pack's health is not the player's health and maximum");
        require(isNear(attributes.get("minecraft:movement"), 0.2f), "the speed of the pack was not used");
        require(isNear(attributes.get("minecraft:knockback_resistance"), 0.5f), "the resistance of the pack was not used");
        require(isNear(attributes.get("minecraft:lava_movement"), 0.02f), "an attribute the pack leaves out changed");

        MobEffectInstance speed;
        speed.mId = MobEffectId::Speed;
        speed.mDuration = 400;
        player.addEffect(speed);
        require(isNear(attributes.get("minecraft:movement"), 0.24f), "an effect lost the speed of the pack");
        player.removeEffect(MobEffectId::Speed);
        require(isNear(attributes.get("minecraft:movement"), 0.2f), "the speed of the pack did not come back");

        // a player saved before the pack keeps the health it had, under the new maximum
        ServerPlayer loaded(id, 5003);
        loaded.initializeAttributes();
        loaded.loadNbt(vanilla.saveNbt("world"), owner.getCodecContext());
        require(loaded.getHealth() == 20.0f && loaded.getMaxHealth() == 30.0f, "a saved player missed the new maximum");

        loadPlayer(directory / "pack", R"("minecraft:health":{"value":60})");
        ServerPlayer full(id, 5004);
        full.initializeAttributes();
        require(full.getHealth() == 20.0f && full.getMaxHealth() == 20.0f,
                "a health without a max went over the player's own maximum");
        EntityDefinitions::loadPacks({});
    }

    const char *const BASE_COMPONENTS = R"("minecraft:type_family":{"family":["player"]},
            "minecraft:health":{"value":20,"max":20},"minecraft:attack":{"damage":1},"minecraft:movement":{"value":0.1})";

    const char *const COMPONENT_GROUPS = R"(
            "strong":{"minecraft:health":{"value":40,"max":40},"minecraft:movement":{"value":0.2},
                      "minecraft:attack":{"damage":5}},
            "normal":{"minecraft:health":{"value":20,"max":20}},
            "timed":{"minecraft:timer":{"time":0.1,"looping":false,"time_down_event":{"event":"test:timed_out"}}},
            "blessed":{"minecraft:spell_effects":{"add_effects":[{"effect":"speed","duration":10}]}},
            "big":{"minecraft:scale":{"value":2}},
            "allowed":{},"refused":{},"late":{},"commanded":{})";

    const char *const EVENTS = R"(
            "test:strong":{"add":{"component_groups":["strong"]}},
            "test:weak":{"remove":{"component_groups":["strong"]}},
            "test:normal":{"remove":{"component_groups":["strong"]},"add":{"component_groups":["normal"]}},
            "test:filtered":{"sequence":[
                {"filters":{"test":"is_family","value":"monster"},"add":{"component_groups":["refused"]}},
                {"filters":{"test":"is_family","value":"player"},"add":{"component_groups":["allowed"]}}]},
            "test:start_timer":{"add":{"component_groups":["timed"]}},
            "test:timed_out":{"add":{"component_groups":["late"]}},
            "test:bless":{"add":{"component_groups":["blessed"]}},
            "test:grow":{"add":{"component_groups":["big"]}},
            "test:shrink":{"remove":{"component_groups":["big"]}},
            "test:command":{"queue_command":{"command":["tag @s add marked","event entity @s test:commanded"]}},
            "test:commanded":{"add":{"component_groups":["commanded"]}})";

    void componentGroups(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Player events", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        loadPlayer(directory / "pack", BASE_COMPONENTS, COMPONENT_GROUPS, EVENTS);
        ServerPlayer &player = *owner.spawnSimulatedPlayer("tester", level, Vector3f(8.5f, 100.0f, 8.5f), 0.0f, 0);
        const auto fire = [&](const char *event) {
            const bool known = EntityEvents::fire(owner, player, event);
            player.tickDefinition(owner);
            return known;
        };
        player.tickDefinition(owner);
        require(player.getMaxHealth() == 20.0f && player.getDefinition().getUnarmedDamage() == 1.0f,
                "the base components were not used");

        player.setHealth(12.0f);
        require(fire("test:strong") && !fire("test:unknown"), "a player's event was not found");
        require(player.getHealth() == 12.0f && player.getMaxHealth() == 40.0f, "a raised maximum changed the health");
        require(isNear(player.getAttributes().get("minecraft:movement"), 0.2f), "a group did not change the speed");
        require(player.getDefinition().getUnarmedDamage() == 5.0f, "a group did not change the attack");

        MobEffectInstance boost;
        boost.mId = MobEffectId::HealthBoost;
        boost.mDuration = 400;
        player.addEffect(boost);
        fire("test:normal");
        require(player.getMaxHealth() == 24.0f && player.getHealth() == 16.0f, "the health boost was lost with the group");
        player.removeEffect(MobEffectId::HealthBoost);
        require(player.getMaxHealth() == 20.0f && player.getHealth() == 16.0f, "the lowered maximum is wrong");
        require(player.getDefinition().getUnarmedDamage() == 1.0f, "a removed group kept its attack");

        // the game does not take the maximum of a removed group back
        player.removeComponentGroup("normal");
        player.setHealth(20.0f);
        fire("test:strong");
        require(player.getMaxHealth() == 40.0f && player.getHealth() == 40.0f, "a full player is not full any more");
        fire("test:weak");
        require(player.getMaxHealth() == 40.0f && !player.getDefinition().hasComponentGroup("strong"),
                "a removed group changed the maximum");

        fire("test:strong");
        player.setHealth(35.0f);
        const Tag saved = player.saveNbt("world");
        const Tag *definitions = saved.get("definitions");
        require(definitions != nullptr && definitions->getList().size() == 2
                        && definitions->getList()[0].asString() == "+minecraft:player"
                        && definitions->getList()[1].asString() == "+strong",
                "the groups are not saved as the game saves them");
        ServerPlayer loaded(NetworkIdentifier(), 5005);
        loaded.initializeAttributes();
        loaded.loadNbt(saved, owner.getCodecContext());
        require(loaded.getDefinition().hasComponentGroup("strong") && loaded.getMaxHealth() == 40.0f
                        && loaded.getHealth() == 35.0f,
                "a loaded player lost its groups or the health they allow");

        fire("test:filtered");
        require(player.getDefinition().hasComponentGroup("allowed") && !player.getDefinition().hasComponentGroup("refused"),
                "the filters of an event are wrong for a player");

        fire("test:bless");
        require(player.hasEffect(MobEffectId::Speed), "the spell effects of a group were not given");

        fire("test:grow");
        require(player.getScale() == 2.0f, "a group did not change the scale");
        fire("test:shrink");
        require(player.getScale() == 1.0f, "a removed group kept its scale");

        // a tenth of a second is two ticks
        fire("test:start_timer");
        level.tickTime();
        player.tickDefinition(owner);
        require(!player.getDefinition().hasComponentGroup("late"), "the timer ran out early");
        level.tickTime();
        player.tickDefinition(owner);
        require(player.getDefinition().hasComponentGroup("late"), "the timer did not fire its event");

        fire("test:command");
        owner.runQueuedActorCommands();
        require(player.hasTag("marked"), "@s of a queued command is not the player");
        require(player.getDefinition().hasComponentGroup("commanded"), "/event did not reach the player");
        EntityDefinitions::loadPacks({});
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-player-definition-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
        componentGroups(directory);
    } catch (const std::exception &error) {
        std::clog << "Player definition regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Component/MobTimedEventsComponent.h"
#include "World/Actor/Mob/Component/MobSensorStateComponent.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Timed entity events", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();

        Arena() {
            mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        }

        void advance(MobActor &mob, int32_t ticks) {
            for (int32_t i = 0; i < ticks; ++i) {
                mLevel.tickTime();
                mob.tick(mOwner);
            }
        }
    };

    void loadPack(const std::filesystem::path &directory) {
        std::filesystem::create_directories(directory / "entities");
        std::ofstream(directory / "entities" / "timed.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:timed"},
                "components": {"minecraft:type_family": {"family": ["waiting"]}},
                "component_groups": {
                    "slow": {"minecraft:timer": {"time": [0.2, 10], "randomInterval": false, "looping": false,
                                                 "time_down_event": {"event": "test:ready", "target": "self"}}},
                    "ready": {"minecraft:type_family": {"family": ["ready"]}, "minecraft:variant": {"value": 2}},
                    "schedule": {"minecraft:scheduler": {"scheduled_events": [
                        {"filters": {"test": "is_family", "value": "never_present"}, "event": "test:invalid"},
                        {"filters": {"all_of": [
                            {"test": "is_family", "value": "ready"},
                            {"test": "is_variant", "operator": ">", "value": 1}
                        ]}, "event": "test:scheduled"},
                        {"filters": {"test": "is_family", "value": "waiting"}, "event": "test:waiting"}
                    ]}},
                    "alternate": {"minecraft:scheduler": {"scheduled_events": ["test:alternate"]}},
                    "invalid_schedule": {"minecraft:scheduler": {"scheduled_events": "test:invalid"}},
                    "weights": {"minecraft:timer": {"random_time_choices": [
                        {"weight": 0, "value": 0.1}, {"weight": -5, "value": 30}
                    ], "time": 30, "looping": "invalid", "time_down_event": "test:weighted"}},
                    "positive_weight": {"minecraft:timer": {"random_time_choices": [
                        {"weight": 0, "value": 30}, {"weight": "default", "value": 0.15}
                    ]}},
                    "invalid_timer": {"minecraft:timer": {"time": {}, "random_time_choices": false}}
                },
                "events": {
                    "test:ready": {"add": {"component_groups": ["ready"]}},
                    "test:scheduled": {"add": {"component_groups": ["scheduled_mark"]}},
                    "test:waiting": {"add": {"component_groups": ["waiting_mark"]}},
                    "test:alternate": {"add": {"component_groups": ["alternate_mark"]}},
                    "test:weighted": {"add": {"component_groups": ["weighted_mark"]}},
                    "test:invalid": {"add": {"component_groups": ["invalid_mark"]}}
                }
            }
        })";
        std::ofstream(directory / "entities" / "sensors.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:sensors"},
                "components": {
                    "minecraft:entity_sensor": {"relative_range": false, "subsensors": [
                        {"range": [2, 1], "minimum_count": 1, "maximum_count": 1, "cooldown": 0.15,
                         "event_filters": {"test": "is_family", "subject": "other", "value": "cow"},
                         "event": "test:activate"},
                        {"minimum_count": 0, "maximum_count": 0, "event_filters": {"test": "is_family", "value": "never_present"},
                         "event": "test:followup"}
                    ]},
                    "minecraft:environment_sensor": {"triggers": "test:unexpected"}
                },
                "component_groups": {
                    "active": {
                        "minecraft:entity_sensor": {"find_players_only": true, "subsensors": [
                            {"minimum_count": 0, "maximum_count": 0, "event": "test:override"}
                        ]},
                        "minecraft:target_nearby_sensor": {
                            "on_inside_range": "test:inside",
                            "on_outside_range": {"event": "test:outside", "target": "self"}
                        },
                        "minecraft:hurt_on_condition": {"damage_conditions": [
                            {"damage_per_tick": 40, "filters": {"test": "is_family", "value": "never_present"}},
                            {"damage_per_tick": 2, "cause": "drowning",
                             "filters": {"test": "is_family", "value": "in_range"}}
                        ]},
                        "minecraft:environment_sensor": {"triggers": [
                            {"filters": {"test": "is_family", "value": "never_present"}, "event": "test:unexpected"},
                            {"event": "test:environment"},
                            {"filters": {"test": "is_family", "value": "environment"},
                             "event": "test:environment_followup"}
                        ]}
                    },
                    "inside": {"minecraft:type_family": {"family": ["in_range"]}},
                    "environment": {"minecraft:type_family": {"family": ["environment"]}}
                },
                "events": {
                    "test:activate": {"add": {"component_groups": ["active"]}},
                    "test:followup": {"add": {"component_groups": ["followup"]}},
                    "test:override": {"add": {"component_groups": ["override_mark"]}},
                    "test:inside": {"add": {"component_groups": ["inside"]}},
                    "test:outside": {"add": {"component_groups": ["outside"]}},
                    "test:environment": {"add": {"component_groups": ["environment"]}},
                    "test:environment_followup": {"add": {"component_groups": ["environment_followup"]}},
                    "test:unexpected": {"add": {"component_groups": ["unexpected"]}}
                }
            }
        })";
        BehaviorPack pack;
        pack.mPath = directory.string();
        EntityDefinitions::loadPacks({pack});
    }

    void transferAndOrder() {
        Arena arena;
        CowActor cow(501, "test:timed");
        cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        cow.addComponentGroup("slow");
        cow.addComponentGroup("schedule");
        cow.tick(arena.mOwner);
        require(cow.hasComponentGroup("waiting_mark"), "the first matching scheduler entry did not fire");
        require(!cow.hasComponentGroup("invalid_mark"), "a nonmatching filter fired an event");
        const auto stamp = cow.saveNbt().getLong("TimeStamp", -1);
        require(stamp == arena.mLevel.getWorldTick() + 4, "the timer did not use the fixed range minimum");
        cow.removeComponentGroup("waiting_mark");
        cow.moveToLevel(arena.mLevel);
        require(cow.getLevelEntity().all_of<MobTimerComponent, MobSchedulerComponent>(),
                "attachment did not materialize the detached states");
        {
            Level destination("timed-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(cow.getLevelEntity().get<MobTimerComponent>().mStamp == stamp, "transfer reset the timer");
            require(cow.getLevelEntity().get<MobSchedulerComponent>().mScheduledEvent == 2,
                    "transfer reset the active scheduler slot");
        }
        require(!cow.getLevelEntity(), "level teardown left a live handle");
        arena.advance(cow, 3);
        require(!cow.hasComponentGroup("waiting_mark") && !cow.hasComponentGroup("ready"),
                "detached ticking repeated the scheduler or fired the timer early");
        cow.moveToLevel(arena.mLevel);
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("ready") && cow.hasComponentGroup("scheduled_mark"),
                "scheduler did not see the timer's group change in the same tick");
        require(cow.saveNbt().getByte("HasExecuted", 0) == 1, "one-shot execution was not saved");

        cow.removeComponentGroup("scheduled_mark");
        cow.addComponentGroup("alternate");
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("alternate_mark"), "replacement scheduler did not select its own entry");
        cow.removeComponentGroup("alternate");
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("scheduled_mark"), "removing the override did not restore the scheduler");
    }

    void sensorTransferAndOrder() {
        Arena arena;
        const Vector3f origin(0.5f, 100.0f, 0.5f);
        auto *target = arena.mOwner.spawnActor(arena.mLevel, "minecraft:cow", Vector3f(1.25f, 100.0f, 0.5f));
        require(target != nullptr, "the sensor target did not spawn");

        CowActor cow(501, "test:sensors");
        cow.getAttributes() = ActorAttributes::createActorDefaults();
        cow.applyDefaults(arena.mOwner.getProperties().getDifficulty());
        cow.setPosition(origin);
        cow.setTarget(arena.mOwner, target->getRuntimeId());
        const float initialHealth = cow.getHealth();
        arena.advance(cow, 1);
        require(!cow.getLevelEntity(), "detached sensor ticking attached the cow");
        require(cow.hasComponentGroup("followup"), "a callback replaced the active subsensor iteration");
        require(cow.hasComponentGroup("inside"), "the target sensor missed a group added by the entity sensor");
        require(cow.getHealth() == initialHealth - 2 && cow.getLastHurtSource().mDeathMessageKey == "death.attack.drown",
                "conditional damage missed the target sensor's group or used the wrong damage cause");
        require(cow.hasComponentGroup("environment_followup") && !cow.hasComponentGroup("unexpected"),
                "environment triggers did not run in order with the current group and filters");

        cow.moveToLevel(arena.mLevel);
        auto first = cow.getLevelEntity();
        const auto &state = first.get<MobSensorStateComponent>();
        require(state.mEntityCooldowns == std::vector<int32_t>{3, 0} && state.mTargetSeenInsideRange,
                "attachment lost the detached sensor state");
        {
            Level destination("sensor-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(!first && cow.getLevelEntity().get<MobSensorStateComponent>().mTargetSeenInsideRange,
                    "transfer lost the target hysteresis state");
        }

        cow.removeComponentGroup("inside");
        cow.setPosition(origin);
        arena.advance(cow, 1);
        require(!cow.getLevelEntity() && !cow.hasComponentGroup("inside") && !cow.hasComponentGroup("override_mark"),
                "teardown lost the target hysteresis or subsensor cooldown");
        cow.moveToLevel(arena.mLevel);
        require(cow.getLevelEntity().get<MobSensorStateComponent>().mEntityCooldowns == std::vector<int32_t>{2},
                "the replacement subsensor did not retain and decrement its cooldown slot");
        const Tag saved = cow.saveNbt();

        target->setPosition(Vector3f(2.5f, 100.0f, 0.5f));
        cow.setPosition(origin);
        arena.advance(cow, 1);
        require(!cow.hasComponentGroup("outside"), "the target left the inside range without crossing the outside range");
        target->setPosition(Vector3f(7.5f, 100.0f, 0.5f));
        cow.setPosition(origin);
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("outside") && !cow.hasComponentGroup("override_mark"),
                "the outside transition or the final cooldown tick was skipped");

        CowActor reloaded(502, "test:sensors");
        reloaded.loadNbt(saved);
        arena.advance(reloaded, 1);
        require(reloaded.hasComponentGroup("override_mark"), "the subsensor cooldown was saved as persistent state");
    }

    void pendingSaveAndRestart() {
        Arena arena;
        Tag saved;
        {
            CowActor cow(501, "test:timed");
            cow.setUniqueId(501);
            cow.moveToLevel(arena.mLevel);
            cow.addComponentGroup("slow");
            arena.advance(cow, 1);
            saved = cow.saveNbt();
        }
        const int64_t stamp = saved.getLong("TimeStamp", -1);
        CowActor loaded(502, "test:timed");
        loaded.loadNbt(saved);
        loaded.setUniqueId(502);
        loaded.removeComponentGroup("slow");
        arena.advance(loaded, 1);
        require(loaded.saveNbt().getLong("TimeStamp", -1) == stamp,
                "a loaded timer lost its pending stamp while its source was absent");
        loaded.moveToLevel(arena.mLevel);
        loaded.addComponentGroup("slow");
        arena.advance(loaded, 1);
        require(loaded.saveNbt().getLong("TimeStamp", -1) == stamp, "loaded timer rolled a new duration");

        loaded.removeComponentGroup("slow");
        loaded.addComponentGroup("slow");
        require(!loaded.saveNbt().contains("TimeStamp"), "timer removal did not invalidate its stamp before a tick");
        arena.advance(loaded, 1);
        require(loaded.saveNbt().getLong("TimeStamp", -1) == arena.mLevel.getWorldTick() + 4,
                "remove and re-add in one tick did not restart the timer");

        Tag executed = loaded.saveNbt();
        executed.putByte("HasExecuted", 1);
        CowActor finished(503, "test:timed");
        finished.loadNbt(executed);
        finished.setUniqueId(503);
        finished.moveToLevel(arena.mLevel);
        arena.advance(finished, 5);
        require(!finished.hasComponentGroup("ready") && finished.saveNbt().getByte("HasExecuted", 0) == 1,
                "reloading an executed one-shot timer caused it to fire again");
    }

    void defaultsAndWeights() {
        Arena arena;
        CowActor cow(501, "test:timed");
        cow.moveToLevel(arena.mLevel);
        cow.addComponentGroup("weights");
        cow.addComponentGroup("invalid_schedule");
        arena.advance(cow, 1);
        require(cow.saveNbt().getLong("TimeStamp", -1) == arena.mLevel.getWorldTick() + 2,
                "an all-zero weighted list did not pick the first entry");
        arena.advance(cow, 2);
        require(cow.hasComponentGroup("weighted_mark"), "the default-looping weighted timer did not fire");
        require(cow.saveNbt().getLong("TimeStamp", -1) == arena.mLevel.getWorldTick() + 2
                        && cow.saveNbt().getByte("HasExecuted", 1) == 0,
                "an invalid looping field did not fall back to looping");
        require(!cow.hasComponentGroup("invalid_mark"), "a non-array scheduler fired an event");

        cow.addComponentGroup("positive_weight");
        arena.advance(cow, 1);
        require(cow.saveNbt().getLong("TimeStamp", -1) == arena.mLevel.getWorldTick() + 3,
                "positive weighted selection did not skip zero weight and default an invalid weight to one");
        cow.addComponentGroup("invalid_timer");
        arena.advance(cow, 1);
        require(cow.saveNbt().getLong("TimeStamp", -1) == arena.mLevel.getWorldTick() + 1,
                "invalid timer fields did not fall back to one tick");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-timed-events-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int status = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        loadPack(directory / "pack");
        transferAndOrder();
        sensorTransferAndOrder();
        pendingSaveAndRestart();
        defaultsAndWeights();
        std::cout << "timed entity event checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        status = 1;
    }
    EntityDefinitions::loadPacks({});
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return status;
}

#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Component/AttackCooldownComponent.h"
#include "World/Actor/Component/MobEffectComponent.h"
#include "World/Actor/Component/SchedulerComponent.h"
#include "World/Actor/Component/TimerComponent.h"
#include "World/Actor/Definition/LookedAtSensor.h"
#include "World/Actor/Component/EntitySensorComponent.h"
#include "World/Actor/Component/LookedAtComponent.h"
#include "World/Actor/Component/TargetNearbyComponent.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "Core/Event/EventBus.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }
};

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
        std::ofstream(directory / "entities" / "cooldowns.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:cooldown"},
                "component_groups": {
                    "slow": {"minecraft:attack_cooldown": {"attack_cooldown_time": 0.25,
                                                          "attack_cooldown_complete_event": "test:slow_done"}},
                    "fast": {"minecraft:attack_cooldown": {"attack_cooldown_time": [0.1, -3],
                                                          "attack_cooldown_complete_event":
                                                              {"event": "test:fast_done", "target": "self"}}},
                    "no_time": {"minecraft:attack_cooldown": {"attack_cooldown_complete_event": "test:done"}},
                    "invalid_time": {"minecraft:attack_cooldown": {"attack_cooldown_time": {},
                                                                  "attack_cooldown_complete_event": "test:done"}},
                    "empty_range": {"minecraft:attack_cooldown": {"attack_cooldown_time": [],
                                                                 "attack_cooldown_complete_event": "test:done"}},
                    "invalid_maximum": {"minecraft:attack_cooldown": {"attack_cooldown_time": [0.1, false],
                                                                     "attack_cooldown_complete_event": "test:done"}},
                    "random": {"minecraft:attack_cooldown": {"attack_cooldown_time": [0.2, 1000, 0.3]}},
                    "phase": {
                        "minecraft:type_family": {"family": ["cooldown_waiting"]},
                        "minecraft:scheduler": {"scheduled_events": [
                            {"filters": {"test": "is_family", "value": "cooldown_ready"}, "event": "test:saw_first"},
                            {"filters": {"test": "is_family", "value": "cooldown_waiting"}, "event": "test:start"}
                        ]}
                    },
                    "phase_first": {"minecraft:attack_cooldown": {"attack_cooldown_complete_event": "test:first_done"}},
                    "phase_ready": {"minecraft:type_family": {"family": ["cooldown_ready"]}},
                    "phase_next": {"minecraft:attack_cooldown": {"attack_cooldown_complete_event": "test:next_done"}}
                },
                "events": {
                    "test:slow_done": {"add": {"component_groups": ["slow_done"]}},
                    "test:fast_done": {"add": {"component_groups": ["fast_done"]}},
                    "test:done": {"add": {"component_groups": ["done"]}},
                    "test:saw_first": {"add": {"component_groups": ["saw_first"]}},
                    "test:start": {"add": {"component_groups": ["phase_first"]}},
                    "test:first_done": {"add": {"component_groups": ["phase_ready", "phase_next"]}},
                    "test:next_done": {"add": {"component_groups": ["next_done"]}}
                }
            }
        })";
        std::ofstream(directory / "entities" / "looked_at.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:looked_at"},
                "component_groups": {
                    "sensing": {"minecraft:looked_at": {
                        "search_radius": 8,
                        "field_of_view": 5,
                        "scale_fov_by_distance": false,
                        "looked_at_cooldown": 0.1,
                        "min_looked_at_duration": 0.3,
                        "look_at_locations": ["feet", {"location": "body", "vertical_offset": 0.5}],
                        "filters": {"test": "is_sneaking", "subject": "other", "value": true},
                        "looked_at_event": {"event": "test:seen", "target": "self"},
                        "not_looked_at_event": "test:not_seen"
                    }},
                    "replacement": {"minecraft:looked_at": {
                        "looked_at_cooldown": 0.1,
                        "min_looked_at_duration": 0.3,
                        "look_at_locations": [{"location": "body", "vertical_offset": 0.5}],
                        "filters": {"test": "is_sneaking", "subject": "other", "value": true},
                        "set_target": "never"
                    }}
                },
                "events": {
                    "test:seen": {"add": {"component_groups": ["seen_mark"]}},
                    "test:not_seen": {"add": {"component_groups": ["not_seen_mark"]}}
                }
            }
        })";
        std::ofstream(directory / "entities" / "effect_aura.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:effect_aura"},
                "component_groups": {
                    "aura": {"minecraft:mob_effect": {
                        "mob_effect": "speed", "effect_range": 3, "effect_time": 1.5, "cooldown_time": 0.2,
                        "ambient": true, "entity_filter": {"test": "is_family", "subject": "other", "value": "player"}
                    }},
                    "continuous": {"minecraft:mob_effect": {
                        "mob_effect": "speed", "effect_range": 3, "effect_time": 0.1
                    }}
                }
            }
        })";
        std::ofstream(directory / "entities" / "despawn.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:despawn"},
                "components": {"minecraft:despawn": {
                    "despawn_from_distance": {"min_distance": 8, "max_distance": 20},
                    "despawn_from_chance": false,
                    "min_range_inactivity_timer": 1
                }},
                "component_groups": {
                    "filtered": {"minecraft:despawn": {
                        "filters": {"test": "distance_to_nearest_player", "operator": ">", "value": 10}
                    }}
                }
            }
        })";
        std::ofstream(directory / "entities" / "land.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:on_land"},
                "components": {
                    "minecraft:drying_out_timer": {
                        "total_time": 0.25, "water_bottle_refill_time": 0.1, "dried_out_event": "test:dried",
                        "recover_after_dried_out_event": "test:recovered", "stopped_drying_out_event": "test:stopped"
                    },
                    "minecraft:inside_block_notifier": {"block_list": [{
                        "block": "minecraft:web", "entered_block_event": "test:entered",
                        "exited_block_event": "test:exited"
                    }]}
                },
                "events": {
                    "test:dried": {"add": {"component_groups": ["dried_mark"]}},
                    "test:recovered": {"remove": {"component_groups": ["dried_mark"]}},
                    "test:stopped": {"add": {"component_groups": ["stopped_mark"]}},
                    "test:entered": {"add": {"component_groups": ["web_mark"]}},
                    "test:exited": {"remove": {"component_groups": ["web_mark"]}}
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
        require(cow.getLevelEntity().all_of<TimerComponent, SchedulerComponent>(),
                "attachment did not materialize the detached states");
        {
            Level destination("timed-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(cow.getLevelEntity().get<TimerComponent>().mStamp == stamp, "transfer reset the timer");
            require(cow.getLevelEntity().get<SchedulerComponent>().mScheduledEvent == 2,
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
        require(first.get<EntitySensorComponent>().mEntityCooldowns == std::vector<int32_t>{3, 0}
                        && first.get<TargetNearbyComponent>().mInsideRange,
                "attachment lost the detached sensor state");
        {
            Level destination("sensor-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(!first && cow.getLevelEntity().get<TargetNearbyComponent>().mInsideRange,
                    "transfer lost the target hysteresis state");
        }

        cow.removeComponentGroup("inside");
        cow.setPosition(origin);
        arena.advance(cow, 1);
        require(!cow.getLevelEntity() && !cow.hasComponentGroup("inside") && !cow.hasComponentGroup("override_mark"),
                "teardown lost the target hysteresis or subsensor cooldown");
        cow.moveToLevel(arena.mLevel);
        require(cow.getLevelEntity().get<EntitySensorComponent>().mEntityCooldowns == std::vector<int32_t>{2},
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

    void cooldownTransferAndGroupReplacement() {
        Arena arena;
        CowActor cow(501, "test:cooldown");
        cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        cow.addComponentGroup("slow");
        arena.advance(cow, 1);
        cow.moveToLevel(arena.mLevel);
        const auto countdown = [&cow] {
            return cow.getLevelEntity().get<AttackCooldownComponent>().mTicksRemaining;
        };
        require(countdown() == 4, "attachment did not preserve the detached countdown");

        cow.removeComponentGroup("slow");
        cow.addComponentGroup("slow");
        arena.advance(cow, 1);
        require(countdown() == 3, "a group change that coalesced before the tick restarted the cooldown");
        {
            Level destination("cooldown-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(countdown() == 3, "transfer restarted the cooldown");
        }
        require(!cow.getLevelEntity(), "level teardown left the cooldown actor attached");
        arena.advance(cow, 1);
        cow.moveToLevel(arena.mLevel);
        require(countdown() == 2 && !cow.hasComponentGroup("slow_done"),
                "teardown lost the detached countdown");
        const Tag saved = cow.saveNbt();

        cow.addComponentGroup("fast");
        arena.advance(cow, 1);
        require(countdown() == 1 && !cow.hasComponentGroup("fast_done"), "the override countdown was not selected");
        arena.advance(cow, 1);
        require(countdown() == 0 && cow.hasComponentGroup("fast_done") && !cow.hasComponentGroup("slow_done"),
                "the selected override did not complete with its own event");
        cow.removeComponentGroup("fast_done");
        arena.advance(cow, 1);
        require(!cow.hasComponentGroup("fast_done"), "the cooldown repeated without a source change");
        cow.removeComponentGroup("fast");
        arena.advance(cow, 1);
        require(countdown() == 4, "removing an override did not restart the restored source");
        cow.removeComponentGroup("slow");
        arena.advance(cow, 1);
        require(!cow.getLevelEntity().all_of<AttackCooldownComponent>(), "the inactive cooldown retained live state");

        CowActor reloaded(502, "test:cooldown");
        reloaded.loadNbt(saved);
        reloaded.setUniqueId(502);
        reloaded.moveToLevel(arena.mLevel);
        arena.advance(reloaded, 1);
        require(reloaded.getLevelEntity().get<AttackCooldownComponent>().mTicksRemaining == 4,
                "a fresh actor restored a transient cooldown from the save");
    }

    void cooldownDefaultsAndPhaseOrder() {
        Arena arena;
        CowActor cow(501, "test:cooldown");
        cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        cow.moveToLevel(arena.mLevel);
        for (const char *group: {"no_time", "invalid_time", "empty_range"}) {
            cow.addComponentGroup(group);
            arena.advance(cow, 1);
            require(cow.hasComponentGroup("done"), "a missing or malformed time did not use the first tick");
            cow.removeComponentGroup(group);
            cow.removeComponentGroup("done");
        }

        cow.addComponentGroup("invalid_maximum");
        arena.advance(cow, 1);
        require(!cow.hasComponentGroup("done"), "an invalid range maximum replaced the minimum");
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("done"), "the malformed maximum did not fall back to the minimum");
        cow.removeComponentGroup("invalid_maximum");

        cow.addComponentGroup("random");
        arena.advance(cow, 1);
        const auto &random = cow.getLevelEntity().get<AttackCooldownComponent>();
        const auto &fields = std::get<EntityDefinitions::AttackCooldown>(random.mSource->mFields);
        require(fields.mMinimumSeconds == 0.2f && fields.mMaximumSeconds == 0.3f
                        && random.mTicksRemaining >= 3 && random.mTicksRemaining <= 5,
                "the random range did not use its first and last entries");
        cow.removeComponentGroup("random");

        cow.addComponentGroup("phase");
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("phase_ready") && !cow.hasComponentGroup("saw_first")
                        && !cow.hasComponentGroup("next_done"),
                "scheduler and cooldown completion no longer run in their original phase order");
        arena.advance(cow, 1);
        require(cow.hasComponentGroup("saw_first") && cow.hasComponentGroup("next_done"),
                "the next tick missed the completed cooldown or its replacement");
    }

    void lookedAtDwellFollowsTheActor() {
        Arena arena;
        CowActor cow(501, "test:looked_at");
        LookedAtSensor sensor;
        cow.setPosition(Vector3f(2.5f, 100.0f, 4.5f));
        cow.moveToLevel(arena.mLevel);
        sensor.tick(arena.mOwner, cow);
        require(!cow.getLevelEntity().all_of<LookedAtComponent>(),
                "a mob without a sensor allocated dwell state");
        cow.setDimension(DimensionType::Nether);
        cow.setDimension(DimensionType::Overworld);
        cow.addComponentGroup("sensing");

        const float eyeHeight = 100.0f + cow.getSize().mHeight * 0.5f + 0.5f;
        const auto addPlayer = [&](uint64_t id, float z, bool sneaking) -> ServerPlayer & {
            const NetworkIdentifier network("looked-at-player", id);
            auto &player = arena.mOwner.getPlayers().try_emplace(network, network, id).first->second;
            player.moveToLevel(arena.mLevel);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setGameType((int32_t) GameType::Survival);
            player.setPosition(Vector3f(2.5f, eyeHeight - MovementPhysics::PLAYER_EYE_HEIGHT, z));
            player.getFlags().set(ActorFlag::Sneaking, sneaking);
            return player;
        };
        ServerPlayer &looker = addPlayer(701, 0.5f, true);
        addPlayer(702, 1.5f, false);
        const auto state = [&]() -> const LookedAtComponent & {
            return cow.getLevelEntity().get<LookedAtComponent>();
        };
        const auto expectDwell = [&](int32_t ticks) {
            require(state().mLookTicks == ticks,
                    "the qualifying player lost dwell time or the closer filtered player passed");
        };

        sensor.tick(arena.mOwner, cow);
        require(!cow.getLevelEntity() && !cow.hasComponentGroup("not_seen_mark") && !cow.hasComponentGroup("seen_mark"),
                "the first detached look fired an event before the minimum dwell");
        cow.moveToLevel(arena.mLevel);
        expectDwell(1);
        {
            Level temporary("looked-at-transfer", 1);
            temporary.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(temporary);
            sensor.tick(arena.mOwner, cow);
            expectDwell(2);
        }
        require(!cow.getLevelEntity(), "level teardown left the sensor attached");
        cow.moveToLevel(arena.mLevel);

        looker.setRotation(Vector3f(0.0f, 180.0f, 0.0f));
        sensor.tick(arena.mOwner, cow);
        expectDwell(0);
        require(cow.hasComponentGroup("not_seen_mark"), "nobody looking fired no event");
        looker.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        for (int tick = 0; tick < 5; ++tick)
            sensor.tick(arena.mOwner, cow);
        expectDwell(5);
        require(!cow.hasComponentGroup("seen_mark"), "a look shorter than the minimum dwell fired the event");

        Level destination("looked-at-target-event", 1);
        destination.setWorldId(arena.mLevel.getWorldId());
        auto &targeting = arena.mOwner.getEventBus().before().mActorTarget;
        const uint32_t subscription = targeting.subscribe([&](ActorTargetBeforeEvent &) { cow.moveToLevel(destination); });
        sensor.tick(arena.mOwner, cow);
        targeting.unsubscribe(subscription);
        expectDwell(0);
        require(cow.getLevelEntity().registry() == &destination.getActorRegistry() && state().mCooldown == 2
                        && cow.getTarget(arena.mOwner) == &looker && cow.hasComponentGroup("seen_mark"),
                "targeting after the dwell threshold lost the cooldown or the looked-at event during transfer");

        for (int tick = 0; tick < 4; ++tick)
            sensor.tick(arena.mOwner, cow);
        expectDwell(0);

        cow.clearTarget();
        cow.addComponentGroup("replacement");
        sensor.tick(arena.mOwner, cow);
        expectDwell(1);
        for (int tick = 0; tick < 5; ++tick)
            sensor.tick(arena.mOwner, cow);
        expectDwell(0);
        require(state().mCooldown == 2 && cow.getTarget(arena.mOwner) == nullptr,
                "the never-target sensor selected a player or did not cool down");

        cow.removeComponentGroup("replacement");
        cow.removeComponentGroup("sensing");
        sensor.tick(arena.mOwner, cow);
        require(!cow.getLevelEntity().all_of<LookedAtComponent>(),
                "removing the effective sensor kept its dwell state");
        cow.addComponentGroup("sensing");
        sensor.tick(arena.mOwner, cow);
        expectDwell(1);
    }

    void despawnFollowsTheDefinition() {
        Arena arena;
        const Vector3f origin(0.5f, 100.0f, 0.5f);
        const NetworkIdentifier id("despawn-player", 720);
        auto &player = arena.mOwner.getPlayers().try_emplace(id, id, 720).first->second;
        player.moveToLevel(arena.mLevel);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setGameType((int32_t) GameType::Survival);
        const auto wait = [&](CowActor &cow, float distance, int32_t ticks) {
            player.setPosition(Vector3f(origin.x + distance, origin.y, origin.z));
            for (int32_t tick = 0; tick < ticks && !cow.isExpired(); ++tick) {
                cow.setPosition(origin);
                arena.advance(cow, 1);
            }
            return cow.isExpired();
        };

        CowActor idle(501, "test:despawn");
        idle.moveToLevel(arena.mLevel);
        idle.setPersistent(false);
        require(!wait(idle, 5.0f, 40) && idle.getInactivityTicks() == 0, "a mob near a player went or grew idle");
        require(!wait(idle, 15.0f, 19), "a mob went before its inactivity timer");
        require(wait(idle, 15.0f, 1), "an idle mob away from the player stayed");

        CowActor distant(502, "test:despawn");
        distant.moveToLevel(arena.mLevel);
        require(!wait(distant, 25.0f, 30), "a persistent mob went");
        distant.setPersistent(false);
        require(wait(distant, 25.0f, 1), "a mob past the maximum distance stayed");

        // the filters alone decide, a persistent mob included
        CowActor filtered(503, "test:despawn");
        filtered.moveToLevel(arena.mLevel);
        filtered.addComponentGroup("filtered");
        require(!wait(filtered, 5.0f, 30), "a mob went against its filters");
        require(wait(filtered, 11.0f, 1), "a mob whose filters hold stayed");
    }

    void driesOutAndFeelsBlocks() {
        Arena arena;
        const Vector3f origin(0.5f, 100.0f, 0.5f);
        CowActor cow(501, "test:on_land");
        cow.getAttributes() = ActorAttributes::createActorDefaults();
        cow.applyDefaults(arena.mOwner.getProperties().getDifficulty());
        cow.moveToLevel(arena.mLevel);
        const auto wait = [&](int32_t ticks) {
            for (int32_t tick = 0; tick < ticks; ++tick) {
                cow.setPosition(origin);
                arena.advance(cow, 1);
            }
        };
        wait(4);
        require(!cow.hasComponentGroup("dried_mark"), "the mob dried out before its time");
        wait(1);
        require(cow.hasComponentGroup("dried_mark"), "the mob did not dry out");
        cow.onWaterSplashed(arena.mOwner);
        require(!cow.hasComponentGroup("dried_mark"), "a splash of water did not help the mob");
        wait(2);
        require(cow.hasComponentGroup("dried_mark"), "the mob did not dry out again after the splash");

        arena.mLevel.setBlockState(0, 100, 0, BlockState("minecraft:web"));
        wait(1);
        require(cow.hasComponentGroup("web_mark"), "entering the block fired no event");
        arena.mLevel.setBlockState(0, 100, 0, BlockState("minecraft:water"));
        wait(1);
        require(!cow.hasComponentGroup("web_mark"), "leaving the block fired no event");
        require(cow.hasComponentGroup("stopped_mark"), "water did not stop the timer");
    }

    void effectAuraDeadlineFollowsTheActor() {
        Arena arena;
        auto &owner = arena.mOwner;
        CowActor cow(501, "test:effect_aura");
        cow.setPosition(Vector3f(2.5f, 100.0f, 2.5f));
        cow.moveToLevel(arena.mLevel);
        cow.addComponentGroup("aura");
        MobEffectAura aura;

        const NetworkIdentifier id("effect-aura-player", 710);
        auto &player = owner.getPlayers().try_emplace(id, id, 710).first->second;
        player.moveToLevel(arena.mLevel);
        player.setPosition(Vector3f(3.5f, 100.0f, 2.5f));
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setGameType((int32_t) GameType::Survival);
        auto *pig = owner.spawnActor(arena.mLevel, "minecraft:pig", Vector3f(2.5f, 100.0f, 3.5f));
        require(pig != nullptr, "the aura fixture pig did not spawn");

        {
            Level destination("effect-aura-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            auto &applied = owner.getEventBus().after().mEffectAdd;
            const uint32_t subscription = applied.subscribe([&](EffectAddAfterEvent &) { cow.moveToLevel(destination); });
            aura.tick(owner, cow);
            applied.unsubscribe(subscription);
            const auto *effect = player.getEffect(MobEffectId::Speed);
            require(effect != nullptr && effect->mDuration == 30 && effect->mAmbient
                            && !pig->hasEffect(MobEffectId::Speed),
                    "the aura did not use the compiled duration, ambient flag and target filter");
            require(cow.getLevelEntity().registry() == &destination.getActorRegistry()
                            && cow.getLevelEntity().get<MobEffectComponent>().mNextTick == 4,
                    "an effect callback dropped the deadline during transfer");
        }

        player.removeEffect(MobEffectId::Speed);
        cow.removeComponentGroup("aura");
        aura.tick(owner, cow);
        cow.addComponentGroup("aura");
        cow.moveToLevel(arena.mLevel);
        ServerTickProbe::advance(owner, 4);
        aura.tick(owner, cow);
        require(!player.hasEffect(MobEffectId::Speed), "group removal or teardown bypassed the inclusive deadline");

        cow.addComponentGroup("continuous");
        aura.tick(owner, cow);
        const auto *effect = player.getEffect(MobEffectId::Speed);
        require(effect != nullptr && effect->mDuration == 2 && !effect->mAmbient
                        && cow.getLevelEntity().get<MobEffectComponent>().mNextTick == 4,
                "a zero cooldown did not bypass the deadline or overwrote it");
        cow.removeComponentGroup("continuous");
        player.removeEffect(MobEffectId::Speed);
        ServerTickProbe::advance(owner, 1);
        aura.tick(owner, cow);
        require(player.hasEffect(MobEffectId::Speed)
                        && cow.getLevelEntity().get<MobEffectComponent>().mNextTick == 9,
                "the aura did not start a new cooldown after its original deadline");

        CowActor restored(502, "test:effect_aura");
        restored.loadNbt(cow.saveNbt());
        restored.moveToLevel(arena.mLevel);
        require(!restored.getLevelEntity().all_of<MobEffectComponent>(),
                "a transient aura deadline persisted through NBT");
        player.removeEffect(MobEffectId::Speed);
        aura.tick(owner, restored);
        require(player.hasEffect(MobEffectId::Speed), "the loaded aura did not start with a fresh cooldown");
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
        lookedAtDwellFollowsTheActor();
        despawnFollowsTheDefinition();
        driesOutAndFeelsBlocks();
        effectAuraDeadlineFollowsTheActor();
        cooldownTransferAndGroupReplacement();
        cooldownDefaultsAndPhaseOrder();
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

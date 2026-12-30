#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/Definition/EntityDefinitions.h"

#include <cstdint>
#include <string>
#include <vector>

class Actor;
class MobActor;
class ServerNetworkHandler;

// the events of an entity definition, on any actor; only mobs and players have component groups to change
class EntityEvents {
public:
    // false when the definition has no such event
    static bool fire(ServerNetworkHandler &owner, Actor &actor, const std::string &event, int32_t depth = 0,
                     Actor *other = nullptr);

    static void fireTrigger(ServerNetworkHandler &owner, Actor &actor, const json::Value *trigger,
                            Actor *other = nullptr, int32_t depth = 0);

    static void fireTriggers(ServerNetworkHandler &owner, Actor &actor, const json::Value *triggers,
                             Actor *other = nullptr);

    // minecraft:environment_sensor: every trigger whose filter holds
    static void fireSensor(ServerNetworkHandler &owner, Actor &actor,
                           const EntityDefinitions::EnvironmentSensor &sensor);

    // runs the upgrades past version; returns the new ActorVersion, the upgrade count of the definition
    static int32_t upgrade(ServerNetworkHandler &owner, MobActor &mob, int32_t version);

    static bool has(const Actor &actor, const std::string &event);

private:
    struct Modifiers {
        std::vector<std::string> mAdded;
        std::vector<std::string> mRemoved;
    };

    // the groups the running event changed, read by the dataDrivenEntityTrigger script event
    static inline Modifiers *sModifiers = nullptr;

    static bool _fire(ServerNetworkHandler &owner, Actor &actor, const std::string &event, int32_t depth, Actor *other,
                      Modifiers &modifiers);

    static bool _run(ServerNetworkHandler &owner, Actor &actor, const json::Value &node, int32_t depth, Actor *other);

    static void _runMobActions(ServerNetworkHandler &owner, MobActor &mob, const json::Value &node);

    static Actor *_resolveTarget(ServerNetworkHandler &owner, Actor &actor, const std::string &target, Actor *other);

    static void _applyGroups(Actor &actor, const json::Value &change, bool add);

    static void _setProperties(ServerNetworkHandler &owner, Actor &actor, const json::Value &properties);

    static void _stopMovement(MobActor &mob, const json::Value &options);

    static void _queueCommands(ServerNetworkHandler &owner, Actor &actor, const json::Value &queue, Actor *other);
};

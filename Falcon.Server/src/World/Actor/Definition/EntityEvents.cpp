#include "World/Actor/Definition/EntityEvents.h"

#include "World/Actor/Definition/EntityDefinitions.h"

#include "World/Actor/ActorPropertyStore.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    const int32_t MAX_DEPTH = 16;
    const char *const SELF_TARGET = "self";
    const char *const BLOCK_TARGET = "block";

    Vector3i blockAt(const Vector3f &position) {
        return Vector3i((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                        (int32_t) std::floor(position.z));
    }

    MobActor *mobOf(Actor &actor) {
        return actor.hasKind<MobFlagComponent>() ? static_cast<MobActor *>(&actor) : nullptr;
    }

    ServerPlayer *playerOf(Actor &actor) {
        return actor.hasKind<PlayerComponent>() ? static_cast<ServerPlayer *>(&actor) : nullptr;
    }

    const json::Value *definitionOf(Actor &actor) {
        if (const MobActor *mob = mobOf(actor))
            return mob->getDefinition();
        if (const ServerPlayer *player = playerOf(actor))
            return player->getDefinition().getJson();
        return EntityDefinitions::find(actor.getIdentifier());
    }

    std::mt19937 &eventRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    bool flagOr(const json::Value &options, const char *key, bool fallback) {
        const json::Value *value = options.get(key);
        return value == nullptr ? fallback : value->boolean(fallback);
    }

    struct ParticleTypeEntry {
        const char *mName;
        int32_t mType;
    };

    const int32_t LEVEL_EVENT_PARTICLE_TYPE = 0x4000;

    const ParticleTypeEntry PARTICLE_TYPES[] = {{"creakingcrumble", 94}};

    void emitParticle(ServerNetworkHandler &owner, Actor &actor, const json::Value &options) {
        const json::Value *name = options.get("particle");
        if (name == nullptr)
            return;

        for (const ParticleTypeEntry &entry: PARTICLE_TYPES) {
            if (name->string() != entry.mName)
                continue;

            owner.broadcastLevelEvent(owner.getLevelFor(actor), LEVEL_EVENT_PARTICLE_TYPE | entry.mType,
                                      actor.getPosition(), 0);
            return;
        }
    }
}

bool EntityEvents::has(const Actor &actor, const std::string &event) {
    const json::Value *definition = definitionOf(actor);
    const json::Value *events = definition == nullptr ? nullptr : definition->get("events");
    return events != nullptr && events->get(event) != nullptr;
}

bool EntityEvents::fire(ServerNetworkHandler &owner, Actor &actor, const std::string &event, int32_t depth,
                        Actor *other) {
    Modifiers modifiers;
    return _fire(owner, actor, event, depth, other, modifiers);
}

bool EntityEvents::_fire(ServerNetworkHandler &owner, Actor &actor, const std::string &event, int32_t depth,
                         Actor *other, Modifiers &modifiers) {
    const json::Value *definition = definitionOf(actor);
    const json::Value *events = definition == nullptr ? nullptr : definition->get("events");
    const json::Value *node = events == nullptr ? nullptr : events->get(event);
    if (node == nullptr)
        return false;

    // a trigger inside fires its own event: each fire reports only the groups its own nodes changed
    Modifiers *outer = sModifiers;
    sModifiers = &modifiers;
    _run(owner, actor, *node, depth, other);
    sModifiers = outer;
    if (MobActor *mob = mobOf(actor))
        mob->spawnPendingRiders(owner);
    owner.getScriptEngine().onDataDrivenEntityTrigger(actor, event, modifiers.mAdded, modifiers.mRemoved);
    return true;
}

int32_t EntityEvents::upgrade(ServerNetworkHandler &owner, MobActor &mob, int32_t version) {
    const json::Value *definition = mob.getDefinition();
    if (definition == nullptr)
        return version;

    const json::Value *description = definition->get("description");
    const json::Value *entityVersion = description == nullptr ? nullptr : description->get("entity_version");
    const json::Value *upgrades = entityVersion == nullptr ? nullptr : entityVersion->get("upgrades");
    if (upgrades == nullptr || !upgrades->isArray())
        return 0;

    // upgrade_to must run 1, 2, 3...: any gap or duplicate drops the whole list
    std::vector<std::pair<int32_t, std::string>> entries;
    for (const std::unique_ptr<json::Value> &entry: upgrades->mArray) {
        const json::Value *to = entry->get("upgrade_to");
        const json::Value *name = entry->get("name");
        if (to == nullptr || name == nullptr || to->integer(0) == 0 || name->string().empty())
            return 0;
        entries.emplace_back(to->integer(0), name->string());
    }
    std::sort(entries.begin(), entries.end());
    for (size_t index = 0; index < entries.size(); ++index) {
        if (entries[index].first != (int32_t) index + 1)
            return 0;
    }

    // the events from the saved version on, then the version jumps to the count
    for (size_t index = (size_t) std::max(version, 0); index < entries.size(); ++index) {
        Modifiers modifiers;
        if (_fire(owner, mob, entries[index].second, 0, nullptr, modifiers))
            owner.getScriptEngine().onEntityUpgrade(mob, entries[index].second, modifiers.mAdded, modifiers.mRemoved);
    }
    return (int32_t) entries.size();
}

void EntityEvents::fireTrigger(ServerNetworkHandler &owner, Actor &actor, const json::Value *trigger, Actor *other,
                               int32_t depth) {
    if (trigger == nullptr)
        return;

    if (trigger->isString()) {
        if (!trigger->mString.empty())
            fire(owner, actor, trigger->mString, depth, other);
        return;
    }

    const json::Value *event = trigger->get("event");
    if (event == nullptr || event->string().empty())
        return;

    const json::Value *target = trigger->get("target");
    if (target != nullptr && target->string() == BLOCK_TARGET) {
        MobActor *mob = mobOf(actor);
        if (mob != nullptr && mob->hasEventBlock())
            mob->fireBlockEvent(owner, mob->getEventBlock(), event->string());
        return;
    }

    Actor *receiver = _resolveTarget(owner, actor, target == nullptr ? SELF_TARGET : target->string(), other);
    if (receiver != nullptr)
        fire(owner, *receiver, event->string(), depth, receiver == &actor ? other : &actor);
}

void EntityEvents::fireTriggers(ServerNetworkHandler &owner, Actor &actor, const json::Value *triggers, Actor *other) {
    if (triggers == nullptr)
        return;

    const auto run = [&owner, &actor, other](const json::Value &trigger) {
        const json::Value *filters = trigger.isObject() ? trigger.get("filters") : nullptr;
        if (filters == nullptr || EntityFilter::test(*filters, owner, actor, other))
            fireTrigger(owner, actor, &trigger, other);
    };

    if (!triggers->isArray()) {
        run(*triggers);
        return;
    }

    for (const std::unique_ptr<json::Value> &trigger: triggers->mArray)
        run(*trigger);
}

void EntityEvents::fireSensor(ServerNetworkHandler &owner, Actor &actor,
                              const EntityDefinitions::EnvironmentSensor &sensor) {
    const ServerPlayer *player = playerOf(actor);
    if (player != nullptr && player->isSpectator())
        return;

    // the other of its filters and events is what the actor rides; looked up again as an event can dismount it
    const auto vehicle = [&]() -> Actor * {
        return actor.isRiding() ? RideSystem::resolve(owner, actor.getVehicleId()) : nullptr;
    };
    for (const auto &trigger: sensor.mTriggers) {
        if (trigger.mFilter == nullptr || EntityFilter::test(*trigger.mFilter, owner, actor, vehicle()))
            fireTrigger(owner, actor, trigger.mTrigger, vehicle());
    }
}

Actor *EntityEvents::_resolveTarget(ServerNetworkHandler &owner, Actor &actor, const std::string &target,
                                    Actor *other) {
    if (target.empty() || target == SELF_TARGET)
        return &actor;
    if (target == "other")
        return other;
    if (target == "player")
        return other != nullptr && other->isPlayer() ? other : nullptr;

    MobActor *mob = mobOf(actor);
    if (mob != nullptr && target == "target")
        return mob->getTarget(owner);
    if (mob != nullptr && target == "parent" && mob->getParentRuntimeId() != 0)
        return MobActor::findActor(owner, mob->getParentRuntimeId());
    return nullptr;
}

void EntityEvents::_applyGroups(Actor &actor, const json::Value &change, bool add) {
    const json::Value *groups = change.get("component_groups");
    MobActor *mob = mobOf(actor);
    ServerPlayer *player = playerOf(actor);
    if (groups == nullptr || (mob == nullptr && player == nullptr))
        return;

    for (const std::unique_ptr<json::Value> &entry: groups->mArray) {
        const std::string group = entry->string();
        if (mob != nullptr && add)
            mob->addComponentGroup(group);
        else if (mob != nullptr)
            mob->removeComponentGroup(group);
        else if (add)
            player->addComponentGroup(group);
        else
            player->removeComponentGroup(group);
        if (sModifiers != nullptr)
            (add ? sModifiers->mAdded : sModifiers->mRemoved).push_back(group);
    }
}

void EntityEvents::_setProperties(ServerNetworkHandler &owner, Actor &actor, const json::Value &properties) {
    const ActorPropertyStore store = ActorPropertyStore::of(actor);
    if (!properties.isObject() || store.mValues == nullptr)
        return;

    bool changed = false;
    for (const std::string &name: properties.mKeys) {
        const ActorPropertyDescription *descriptor = store.find(name);
        const json::Value *value = properties.get(name);
        if (descriptor != nullptr && value != nullptr && store.assign(*descriptor, *value, actor))
            changed = true;
    }
    if (!changed)
        return;

    if (ServerPlayer *player = playerOf(actor))
        owner.syncPlayerProperties(*player);
    else
        owner.syncActorProperties(static_cast<ServerActor &>(actor));
}

void EntityEvents::_stopMovement(MobActor &mob, const json::Value &options) {
    mob.getNavigation().stop(mob);

    Vector3f motion = mob.getMotion();
    if (flagOr(options, "stop_horizontal_movement", true)) {
        motion.x = 0.0f;
        motion.z = 0.0f;
    }
    if (flagOr(options, "stop_vertical_movement", true))
        motion.y = 0.0f;
    mob.setMotion(motion);
}

void EntityEvents::_queueCommands(ServerNetworkHandler &owner, Actor &actor, const json::Value &queue, Actor *other) {
    const json::Value *command = queue.get("command");
    const json::Value *target = queue.get("target");
    Actor *executor = _resolveTarget(owner, actor, target == nullptr ? SELF_TARGET : target->string(), other);
    if (command == nullptr || executor == nullptr)
        return;

    if (command->isString()) {
        owner.queueActorCommand(*executor, command->mString);
        return;
    }

    for (const std::unique_ptr<json::Value> &entry: command->mArray) {
        if (entry->isString())
            owner.queueActorCommand(*executor, entry->mString);
    }
}

void EntityEvents::_runMobActions(ServerNetworkHandler &owner, MobActor &mob, const json::Value &node) {
    if (node.get("reset_target") != nullptr)
        mob.clearTarget();
    if (const json::Value *stop = node.get("stop_movement"))
        _stopMovement(mob, *stop);
    if (node.get("set_home_position") != nullptr)
        mob.setHomePosition(mob.getPosition());

    if (const json::Value *drop = node.get("drop_item")) {
        const json::Value *slot = drop->get("slot");
        if (slot != nullptr
            && mob.getEquipment().dropSlot(owner, owner.getLevelFor(mob), mob.getPosition(), slot->string()))
            mob.getEquipment().broadcast(owner, mob);
    }

    if (const json::Value *homeEvent = node.get("execute_event_on_home_block")) {
        const json::Value *name = homeEvent->get("event");
        if (name != nullptr && mob.hasHome())
            mob.fireBlockEvent(owner, blockAt(mob.getHomePosition()), name->string());
    }
}

bool EntityEvents::_run(ServerNetworkHandler &owner, Actor &actor, const json::Value &node, int32_t depth,
                        Actor *other) {
    if (depth > MAX_DEPTH || !node.isObject())
        return false;

    if (const json::Value *filters = node.get("filters")) {
        if (!EntityFilter::test(*filters, owner, actor, other))
            return false;
    }

    if (const json::Value *remove = node.get("remove"))
        _applyGroups(actor, *remove, false);
    if (const json::Value *add = node.get("add"))
        _applyGroups(actor, *add, true);

    if (const json::Value *properties = node.get("set_property"))
        _setProperties(owner, actor, *properties);

    if (MobActor *mob = mobOf(actor))
        _runMobActions(owner, *mob, node);

    if (const json::Value *sound = node.get("play_sound")) {
        const json::Value *name = sound->get("sound");
        if (name != nullptr)
            actor.playDefinitionSound(owner, name->string());
    }

    if (const json::Value *particle = node.get("emit_particle"))
        emitParticle(owner, actor, *particle);

    if (const json::Value *queue = node.get("queue_command"))
        _queueCommands(owner, actor, *queue, other);

    if (const json::Value *sequence = node.get("sequence")) {
        for (const std::unique_ptr<json::Value> &entry: sequence->mArray)
            _run(owner, actor, *entry, depth + 1, other);
    }

    if (const json::Value *firstValid = node.get("first_valid")) {
        for (const std::unique_ptr<json::Value> &entry: firstValid->mArray) {
            if (_run(owner, actor, *entry, depth + 1, other))
                break;
        }
    }

    if (const json::Value *randomize = node.get("randomize")) {
        int32_t total = 0;
        for (const std::unique_ptr<json::Value> &entry: randomize->mArray)
            total += entry->get("weight") != nullptr ? std::max(0, entry->get("weight")->integer(1)) : 1;

        if (total > 0) {
            int32_t roll = std::uniform_int_distribution<int32_t>(0, total - 1)(eventRandom());
            for (const std::unique_ptr<json::Value> &entry: randomize->mArray) {
                roll -= entry->get("weight") != nullptr ? std::max(0, entry->get("weight")->integer(1)) : 1;
                if (roll < 0) {
                    _run(owner, actor, *entry, depth + 1, other);
                    break;
                }
            }
        }
    }

    if (const json::Value *trigger = node.get("trigger"))
        fireTrigger(owner, actor, trigger, other, depth + 1);

    return true;
}

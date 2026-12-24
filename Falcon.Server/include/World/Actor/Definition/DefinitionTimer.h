#pragma once

#include "World/Actor/Definition/EntityDefinitions.h"

#include <entt/entity/fwd.hpp>

class Actor;
class ServerNetworkHandler;
class Tag;

// minecraft:timer: its state is the TimerComponent of the actor's entity
class DefinitionTimer {
public:
    // source is the active component, nullptr without one; the event can move the actor to another entity
    static void tick(ServerNetworkHandler &owner, Actor &actor, entt::handle entity,
                     const EntityDefinitions::Component *source);

    // a group with a timer was removed: adding it back in the same event starts the count over
    static void restart(entt::handle entity);

    static void save(entt::handle entity, Tag &data);

    static void load(entt::handle entity, const Tag &data);
};

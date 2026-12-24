#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/ActorPropertySchema.h"
#include "World/Actor/ActorPropertyValues.h"

#include <string>
#include <vector>

class Actor;

// the entity property schema and values of a player or a server actor; null values for anything else
struct ActorPropertyStore {
    const std::vector<ActorPropertyDescription> *mSchema = nullptr;
    // mutable through a const actor
    ActorPropertyValues *mValues = nullptr;

    static ActorPropertyStore of(const Actor &actor);

    const ActorPropertyDescription *find(const std::string &name) const;

    // a value as a definition writes it, Molang on the actor included; false when nothing changed
    bool assign(const ActorPropertyDescription &descriptor, const json::Value &value, const Actor &actor) const;
};

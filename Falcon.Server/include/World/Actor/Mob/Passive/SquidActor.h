#pragma once

#include "World/Actor/Mob/Passive/AbstractSquidActor.h"

class SquidActor : public AbstractSquidActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:squid";

    using AbstractSquidActor::AbstractSquidActor;

    ActorSize getSize() const override {
        return definitionSize({0.95f, 0.95f});
    }
};

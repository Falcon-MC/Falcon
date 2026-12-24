#pragma once

#include "World/Actor/Mob/Passive/AbstractSquidActor.h"

class GlowSquidActor : public AbstractSquidActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:glow_squid";

    using AbstractSquidActor::AbstractSquidActor;

    ActorSize getSize() const override {
        return definitionSize({0.475f, 0.95f});
    }
};

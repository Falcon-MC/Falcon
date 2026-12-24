#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class CaveSpiderActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:cave_spider";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.7f, 0.5f});
    }

    float getDefaultMaxHealth() const override {
        return 12.0f;
    }
};

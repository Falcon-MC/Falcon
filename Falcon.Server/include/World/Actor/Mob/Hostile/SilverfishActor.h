#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class SilverfishActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:silverfish";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.4f, 0.3f});
    }

    float getDefaultMaxHealth() const override {
        return 8.0f;
    }
};

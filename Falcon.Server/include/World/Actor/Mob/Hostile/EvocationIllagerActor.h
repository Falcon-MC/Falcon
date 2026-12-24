#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class EvocationIllagerActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:evocation_illager";

    using HostileActor::HostileActor;

    float getAdultRidingHeight() const override {
        return HUMANOID_RIDING_HEIGHT;
    }

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.9f});
    }

    float getDefaultMaxHealth() const override {
        return 24.0f;
    }

    int getExperienceDrop() const override {
        return 10;
    }
};

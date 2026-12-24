#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class ZombieNautilusActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:zombie_nautilus";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.875f, 0.95f});
    }

    float getDefaultMaxHealth() const override {
        return 15.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {-0.6f, 0.25f, -0.5f, 0.2f};
    }

    bool preventsSleep() const override {
        return false;
    }

    int getExperienceDrop() const override {
        return randomRange(1, 3);
    }
};

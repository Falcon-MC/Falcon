#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class ZombieVillagerActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:zombie_villager";

    using HostileActor::HostileActor;

    float getAdultRidingHeight() const override {
        return HUMANOID_RIDING_HEIGHT;
    }

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.9f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    bool curesIntoTrader() const override {
        return true;
    }
};

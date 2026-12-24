#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class CreakingActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:creaking";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.9f, 2.7f});
    }

    float getDefaultMaxHealth() const override {
        return 1.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {0.0f, 0.85f, 0.0f, 0.85f};
    }

    bool preventsSleep() const override {
        return false;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

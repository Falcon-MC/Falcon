#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class CamelHuskActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:camel_husk";

    using PassiveActor::PassiveActor;

    static constexpr float RIDE_SPRINT_MULTIPLIER = 2.5f;

    float getRideSprintMultiplier() const override {
        return RIDE_SPRINT_MULTIPLIER;
    }

    ActorSize getSize() const override {
        return definitionSize({1.7f, 2.375f});
    }

    float getDefaultMaxHealth() const override {
        return 32.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

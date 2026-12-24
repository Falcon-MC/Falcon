#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class PigActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:pig";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.9f, 0.9f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

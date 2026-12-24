#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class CatActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:cat";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.48f, 0.56f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

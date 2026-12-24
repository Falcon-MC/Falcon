#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class TurtleActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:turtle";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({1.2f, 0.4f});
    }

    float getDefaultMaxHealth() const override {
        return 30.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

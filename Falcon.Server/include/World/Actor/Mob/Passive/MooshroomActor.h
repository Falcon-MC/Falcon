#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class MooshroomActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:mooshroom";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.9f, 1.3f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

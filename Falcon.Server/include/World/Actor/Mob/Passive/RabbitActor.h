#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class RabbitActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:rabbit";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.402f, 0.402f});
    }

    float getDefaultMaxHealth() const override {
        return 3.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

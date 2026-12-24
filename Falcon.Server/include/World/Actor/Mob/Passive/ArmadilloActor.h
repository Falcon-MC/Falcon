#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class ArmadilloActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:armadillo";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.7f, 0.65f});
    }

    float getDefaultMaxHealth() const override {
        return 12.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {0.6f, 0.84f, 0.0f, 0.84f};
    }
};

#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class FrogActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:frog";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.5f, 0.55f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }

    bool syncsTargetData() const override {
        return true;
    }
};

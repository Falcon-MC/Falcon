#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class SkeletonHorseActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:skeleton_horse";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({1.4f, 1.6f});
    }

    float getDefaultMaxHealth() const override {
        return 15.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

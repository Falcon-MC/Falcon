#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class GoatActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:goat";

    using NeutralActor::NeutralActor;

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

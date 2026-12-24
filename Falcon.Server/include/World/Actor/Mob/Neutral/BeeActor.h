#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class BeeActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:bee";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return definitionSize({0.55f, 0.5f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

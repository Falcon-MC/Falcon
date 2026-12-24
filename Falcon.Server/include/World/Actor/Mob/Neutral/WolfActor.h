#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class WolfActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:wolf";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.8f});
    }

    float getDefaultMaxHealth() const override {
        return 8.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

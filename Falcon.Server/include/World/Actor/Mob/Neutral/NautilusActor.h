#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class NautilusActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:nautilus";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return definitionSize({0.875f, 0.95f});
    }

    float getDefaultMaxHealth() const override {
        return 15.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {-0.6f, 0.25f, -0.5f, 0.2f};
    }
};

#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class PandaActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:panda";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return definitionSize({1.7f, 1.5f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {0.85f, 0.95f, 0.0f, 0.85f};
    }
};

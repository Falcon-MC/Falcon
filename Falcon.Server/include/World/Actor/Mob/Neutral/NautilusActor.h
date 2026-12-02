#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class NautilusActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:nautilus";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return nominalSizeOr({0.875f, 0.95f});
    }

    float getDefaultMaxHealth() const override {
        return 15.0f;
    }
};

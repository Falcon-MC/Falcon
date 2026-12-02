#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class PandaActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:panda";

    using NeutralActor::NeutralActor;

    ActorSize getSize() const override {
        return nominalSizeOr({1.7f, 1.5f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }
};

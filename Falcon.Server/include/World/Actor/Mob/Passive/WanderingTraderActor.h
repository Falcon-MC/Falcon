#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class WanderingTraderActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:wandering_trader";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.9f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

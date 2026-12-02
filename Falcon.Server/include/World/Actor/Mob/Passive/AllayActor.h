#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class AllayActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:allay";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return nominalSizeOr({0.6f, 0.6f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    int getExperienceDrop() const override {
        return 0;
    }

    bool hasGravity() const override {
        return false;
    }
};

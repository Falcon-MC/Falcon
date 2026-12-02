#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class HappyGhastActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:happy_ghast";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return nominalSizeOr({4.0f, 4.0f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    bool hasGravity() const override {
        return false;
    }
};

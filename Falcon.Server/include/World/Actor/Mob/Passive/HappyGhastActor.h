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

    MobOffsets getOffsets() const override {
        return {0.0f, 0.5f, 0.45f, 0.2f};
    }

    bool hasGravity() const override {
        return false;
    }
};

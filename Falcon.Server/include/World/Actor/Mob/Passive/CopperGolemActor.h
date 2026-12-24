#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class CopperGolemActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:copper_golem";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.49f, 0.98f});
    }

    float getDefaultMaxHealth() const override {
        return 12.0f;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

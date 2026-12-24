#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class ParrotActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:parrot";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return nominalSizeOr({0.5f, 1.0f});
    }

    float getDefaultMaxHealth() const override {
        return 6.0f;
    }

    MobOffsets getOffsets() const override {
        return ANIMAL_OFFSETS;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mFlapsWings = true;
        return physics;
    }

    bool hasGravity() const override {
        return false;
    }
};

#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class ChickenActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:chicken";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.8f});
    }

    float getDefaultMaxHealth() const override {
        return 4.0f;
    }

    MobOffsets getOffsets() const override {
        return ANIMAL_OFFSETS;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mFlapsWings = true;
        return physics;
    }
};

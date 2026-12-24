#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class SquidActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:squid";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.95f, 0.95f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mSwims = true;
        return physics;
    }
};

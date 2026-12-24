#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class ParrotActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:parrot";

    using PassiveActor::PassiveActor;

    void tick(ServerNetworkHandler &owner) override;

    ActorSize getSize() const override {
        return definitionSize({0.5f, 1.0f});
    }

    float getDefaultMaxHealth() const override {
        return 6.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mFlapsWings = true;
        return physics;
    }
};

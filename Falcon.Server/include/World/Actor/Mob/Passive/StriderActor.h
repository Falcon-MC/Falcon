#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

#include <optional>

class StriderActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:strider";

    static constexpr float STEP_HEIGHT = 0.5f;

    int getExperienceDrop() const override {
        return randomRange(1, 2);
    }

    using PassiveActor::PassiveActor;

    void tick(ServerNetworkHandler &owner) override;

    ActorSize getSize() const override {
        return definitionSize({0.9f, 1.7f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mStepHeight = STEP_HEIGHT;
        return physics;
    }

private:
    void _tickLavaRide(ServerNetworkHandler &owner);

    // where its rider set out on the lava of the overworld
    std::optional<Vector3f> mLavaRideStart;
};

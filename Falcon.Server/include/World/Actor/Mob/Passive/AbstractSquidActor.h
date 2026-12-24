#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

// swims in the direction its goals give it: no path and no move control
class AbstractSquidActor : public PassiveActor {
public:
    using PassiveActor::PassiveActor;

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    float getJumpPower() const override {
        return 0.2f;
    }

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = PassiveActor::getPhysics();
        physics.mSwims = true;
        return physics;
    }

    const Vector3f &getSwimDirection() const {
        return mSwimDirection;
    }

    // blocks a tick
    void setSwimDirection(const Vector3f &direction) {
        mSwimDirection = direction;
    }

    void tickMovement(ServerNetworkHandler &owner) override;

    void onDamaged(ServerNetworkHandler &owner, Actor *attacker) override;

private:
    void _swim(ServerNetworkHandler &owner);

    void _tilt(const Vector3f &course);

    void _emitBubbles(ServerNetworkHandler &owner);

    Vector3f mSwimDirection;
    float mPitch = 0.0f;
};

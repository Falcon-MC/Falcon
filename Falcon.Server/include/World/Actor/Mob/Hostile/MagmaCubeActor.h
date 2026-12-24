#pragma once

#include "World/Actor/Mob/Hostile/AbstractSlimeActor.h"

class MagmaCubeActor : public AbstractSlimeActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:magma_cube";

    using AbstractSlimeActor::AbstractSlimeActor;

    float getContactDamage() const override;

    bool idlesFasterInLight() const override {
        return false;
    }

    float getJumpPower() const override {
        return AbstractSlimeActor::getJumpPower() + (float) getSizeVariant() * SIZE_JUMP_BONUS;
    }

    static constexpr float SIZE_JUMP_BONUS = 0.1f;

    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = AbstractSlimeActor::getPhysics();
        physics.mIgnoresLava = true;
        return physics;
    }

    const LootTable *getLootTable() const override;

protected:
    void _tookOff(ServerNetworkHandler &owner) override;
};

#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class DolphinActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:dolphin";

    using NeutralActor::NeutralActor;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    std::optional<EntityDefinitions::MovementControl> getBuiltInMovement() const override {
        EntityDefinitions::MovementControl movement;
        movement.mKind = EntityDefinitions::MovementControl::Kind::Dolphin;
        return movement;
    }

    ActorSize getSize() const override {
        return definitionSize({0.9f, 0.6f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    std::optional<MobFlop> getFlop() const override {
        return MobFlop{};
    }

    // it swims at the speed its controls ask for, not at minecraft:underwater_movement
    PhysicsComponent getPhysics() const override {
        PhysicsComponent physics = NeutralActor::getPhysics();
        physics.mUnderwaterSpeed = getTravelSpeed();
        return physics;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

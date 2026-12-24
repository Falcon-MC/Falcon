#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

#include <cstdint>

class BlazeActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:blaze";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.5f, 1.8f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    int getExperienceDrop() const override {
        return 10;
    }

    bool idlesFasterInLight() const override {
        return false;
    }

    void tickMovement(ServerNetworkHandler &owner) override;

private:
    // hovers its head around its target's, and floats down without one
    void _hover(ServerNetworkHandler &owner);

    float mHoverOffset = 0.0f;
    int32_t mHoverTicks = 0;
};

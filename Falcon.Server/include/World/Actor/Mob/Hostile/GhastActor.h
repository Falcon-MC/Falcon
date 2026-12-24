#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class GhastActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:ghast";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return nominalSizeOr({4.0f, 4.0f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    MobOffsets getOffsets() const override {
        return {0.0f, 0.5f, 0.5f, 0.2f};
    }

    bool preventsSleep() const override {
        return false;
    }

    bool hasGravity() const override {
        return false;
    }
};

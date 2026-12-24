#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class BreezeActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:breeze";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.77f});
    }

    float getDefaultMaxHealth() const override {
        return 30.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {0.0f, 0.7f, 0.0f, 0.76f};
    }

    bool preventsSleep() const override {
        return false;
    }

    int getExperienceDrop() const override {
        return 10;
    }

    // no fall hurts it: the height that would hurt another mob is only heard
    void causeFallDamage(ServerNetworkHandler &owner, float distance) override;
};

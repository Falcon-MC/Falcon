#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class GhastActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:ghast";

    using HostileActor::HostileActor;

    ActorSize getSize() const override {
        return definitionSize({4.0f, 4.0f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return {0.0f, 0.5f, 0.5f, 0.2f};
    }

    void onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override;

    bool preventsSleep() const override {
        return false;
    }
};

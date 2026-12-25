#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class SkeletonActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:skeleton";

    using HostileActor::HostileActor;

    float getAdultRidingHeight() const override {
        return HUMANOID_RIDING_HEIGHT;
    }

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.9f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    void kill(ServerNetworkHandler &owner, ServerPlayer *source = nullptr, int32_t lootingLevel = 0) override;
};

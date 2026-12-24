#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class HoglinActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:hoglin";

    using HostileActor::HostileActor;

    bool shouldRemoveInPeaceful() const override {
        return MobActor::shouldRemoveInPeaceful();
    }

    ActorSize getSize() const override {
        return definitionSize({1.4f, 1.4f});
    }

    float getDefaultMaxHealth() const override {
        return 40.0f;
    }

    bool preventsSleep() const override {
        return false;
    }

    int getExperienceDrop() const override;
};

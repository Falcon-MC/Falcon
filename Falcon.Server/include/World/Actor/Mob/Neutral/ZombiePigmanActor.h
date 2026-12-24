#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class ZombiePigmanActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:zombie_pigman";

    using NeutralActor::NeutralActor;

    float getAdultRidingHeight() const override {
        return HUMANOID_RIDING_HEIGHT;
    }

    bool shouldRemoveInPeaceful() const override {
        return true;
    }

    ActorSize getSize() const override {
        return definitionSize({0.6f, 1.9f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    bool preventsSleep() const override {
        return getFlags().get(ActorFlag::Angry);
    }

    int getExperienceDrop() const override {
        return 5;
    }
};

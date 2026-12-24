#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class EndermanActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:enderman";

    using NeutralActor::NeutralActor;

    bool shouldRemoveInPeaceful() const override {
        return true;
    }

    ActorSize getSize() const override {
        return definitionSize({0.6f, 2.9f});
    }

    float getDefaultMaxHealth() const override {
        return 40.0f;
    }

    bool preventsSleep() const override {
        return getFlags().get(ActorFlag::Angry);
    }

    int getExperienceDrop() const override {
        return 5;
    }

    void onDamaged(ServerNetworkHandler &owner, Actor *attacker) override;
};

#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class OcelotActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:ocelot";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.7f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    AABBRelativeSizeUpdateComponent getPointShares() const override {
        return ANIMAL_POINTS;
    }
};

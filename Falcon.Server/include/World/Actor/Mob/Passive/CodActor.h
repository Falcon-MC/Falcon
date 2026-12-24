#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class CodActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:cod";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.3f});
    }

    float getDefaultMaxHealth() const override {
        return 3.0f;
    }

    std::optional<MobFlop> getFlop() const override {
        return MobFlop{};
    }
};

#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"

class TadpoleActor : public PassiveActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:tadpole";

    using PassiveActor::PassiveActor;

    ActorSize getSize() const override {
        return definitionSize({0.6f, 0.8f});
    }

    float getDefaultMaxHealth() const override {
        return 6.0f;
    }

    std::optional<MobFlop> getFlop() const override {
        return MobFlop{0.8f, 0.1f};
    }
};

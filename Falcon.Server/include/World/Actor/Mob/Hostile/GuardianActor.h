#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

#include <cstdint>
#include <string>

class GuardianActor : public HostileActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:guardian";

    GuardianActor(uint64_t runtimeId, const std::string &identifier);

    ActorSize getSize() const override {
        return definitionSize({0.85f, 0.85f});
    }

    float getDefaultMaxHealth() const override {
        return 30.0f;
    }

    float getMaxHeadPitch() const override {
        return 180.0f;
    }

    std::optional<MobFlop> getFlop() const override {
        return MobFlop{0.5f, 0.4f, false};
    }

    int getExperienceDrop() const override {
        return 10;
    }

    // target data drives the laser: GuardianAttackGoal sets it only while charging
    bool syncsTargetData() const override {
        return false;
    }
};

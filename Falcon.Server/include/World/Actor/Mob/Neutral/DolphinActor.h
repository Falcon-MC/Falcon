#pragma once

#include "World/Actor/Mob/Neutral/NeutralActor.h"

class DolphinActor : public NeutralActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:dolphin";

    using NeutralActor::NeutralActor;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    ActorSize getSize() const override {
        return nominalSizeOr({0.9f, 0.6f});
    }

    float getDefaultMaxHealth() const override {
        return 10.0f;
    }

    int getExperienceDrop() const override {
        return 0;
    }
};

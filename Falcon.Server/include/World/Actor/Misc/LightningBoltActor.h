#pragma once

#include "World/Actor/ServerActor.h"

class LightningBoltActor final : public ServerActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:lightning_bolt";

    LightningBoltActor(uint64_t runtimeId, const std::string &identifier) : ServerActor(runtimeId, identifier) {
        setProjectile(true);
        // a strike resolves on spawn, before the next tick can move it as a projectile
        setLimitedLife(1);
    }

    void strike(ServerNetworkHandler &owner);
};

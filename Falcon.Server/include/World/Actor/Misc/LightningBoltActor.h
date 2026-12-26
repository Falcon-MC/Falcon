#pragma once

#include "World/Actor/ServerActor.h"

class LightningBoltActor final : public ServerActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:lightning_bolt";

    using ServerActor::ServerActor;

    void onSpawn(ServerNetworkHandler &owner) override;
};

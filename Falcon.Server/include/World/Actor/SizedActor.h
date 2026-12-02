#pragma once

#include "World/Actor/ServerActor.h"

class SizedActor : public ServerActor {
public:
    SizedActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size, bool projectile)
            : ServerActor(runtimeId, identifier) {
        setNominalSize(size);
        setProjectile(projectile);
    }
};

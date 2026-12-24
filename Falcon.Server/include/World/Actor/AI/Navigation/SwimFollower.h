#pragma once

#include "World/Actor/AI/Navigation/PathFollower.h"

// minecraft:navigation.swim: only follows a path in a liquid
class SwimFollower final : public PathFollower {
public:
    Vector3f position(Step &step) const override;

    bool canUpdate(Step &step) const override;

    bool update(Step &step, const Vector3f &position) const override;

    std::optional<Vector3f> aim(Step &step) const override;

    bool searchesOnGround() const override {
        return false;
    }

    int32_t checkTicks() const override {
        return 250;
    }
};

#pragma once

#include "World/Actor/AI/Navigation/PathFollower.h"

// minecraft:navigation.fly: gravity leaves the mob while it follows a path
class FlyFollower : public PathFollower {
public:
    Vector3f position(Step &step) const override;

    bool canUpdate(Step &step) const override;

    bool update(Step &step, const Vector3f &position) const override;

    void drift(Step &step) const override;

    std::optional<Vector3f> aim(Step &step) const override;

    bool suspendsGravity() const override {
        return true;
    }
};

// minecraft:navigation.float: the game's never follows a path, its mobs float to where float_wander sends their move
// control. That goal goes through the navigation here
class FloatFollower final : public FlyFollower {
public:
    bool canUpdate(Step &step) const override;

    bool suspendsGravity() const override {
        return false;
    }
};

// minecraft:navigation.hover
class HoverFollower final : public FlyFollower {
public:
    Vector3f position(Step &step) const override;

    bool update(Step &step, const Vector3f &position) const override;

    void drift(Step &step) const override;

    std::optional<Vector3f> aim(Step &step) const override;

    bool suspendsGravity() const override {
        return false;
    }

    float checkDistance() const override {
        return 0.5f;
    }
};

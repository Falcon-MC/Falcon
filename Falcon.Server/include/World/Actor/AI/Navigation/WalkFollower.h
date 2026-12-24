#pragma once

#include "World/Actor/AI/Navigation/PathFollower.h"

// minecraft:navigation.walk
class WalkFollower : public PathFollower {
public:
    Vector3f position(Step &step) const override;

    bool canUpdate(Step &step) const override;

    bool update(Step &step, const Vector3f &position) const override;

    std::optional<Vector3f> aim(Step &step) const override;

protected:
    // reaches the points before `end` closer than the radius, then looks for a straight way past them
    static bool _advance(Step &step, const Vector3f &position, float radiusSquared, size_t end);

    // the last point of the same type in a row from the current one on
    static size_t _endOfType(const Path &path);

    // the wither: a walker that needs no ground
    static bool _flies(const Step &step);

private:
    static bool _isHeldByDoor(Step &step, size_t index);

    static bool _isWayClear(Step &step, const Vector3f &from, const Vector3f &to);
};

// minecraft:navigation.climb: a spider goes on in a straight line once its path is over
class ClimbFollower final : public WalkFollower {
public:
    bool canUpdate(Step &step) const override;

    std::optional<Vector3f> aimWithoutPath(Step &step) const override;

    void prepare(Step &step) const override;

    bool keepsDestination() const override {
        return true;
    }
};

// minecraft:navigation.generic: walks on land, swims in water
class GenericFollower final : public WalkFollower {
public:
    Vector3f position(Step &step) const override;

    bool update(Step &step, const Vector3f &position) const override;

    std::optional<Vector3f> aim(Step &step) const override;

    void prepare(Step &step) const override;
};

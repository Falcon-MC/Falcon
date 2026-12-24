#pragma once

#include "World/Actor/AI/Control/MoveControlKind.h"

#include <cstdint>

class Level;

// minecraft:movement.fly
class FlyMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;
};

// minecraft:movement.hover: brakes on every tick, harder over its last block
class HoverMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;
};

// minecraft:movement.glide: turns slowly, gains speed in a straight line and turns back from the walls it hits
class GlideMoveControl : public MoveControlKind {
public:
    explicit GlideMoveControl(const EntityDefinitions::MovementControl &definition);

    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    void _hitWall(MobActor &mob, const MoveControl &control);

    float mStartSpeed;
    float mTurningSpeed;
    float mSpeed;
    Vector3f mBlockedPosition;
    int32_t mCollisions = 0;
};

// minecraft:movement.sway: swims where it looks
class SwayMoveControl : public MoveControlKind {
public:
    explicit SwayMoveControl(const EntityDefinitions::MovementControl &definition);

    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    void _sway(MobActor &mob, float dy) const;

    float mAmplitude;
    float mFrequency;
};

// minecraft:movement.dolphin: swims, and leaps out of the water when its path asks for it
class DolphinMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    void _tickBreach(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control);

    void _leap(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl);

    // five blocks of open water ahead, with air above them
    static bool _canLeap(Level &level, const Vector3f &position, int32_t dx, int32_t dz);

    bool mBreaching = false;
};

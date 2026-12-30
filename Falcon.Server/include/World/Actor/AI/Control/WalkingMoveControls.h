#pragma once

#include "World/Actor/AI/Control/MoveControlKind.h"

#include <cstdint>

// minecraft:movement.basic
class BasicMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;
};

// minecraft:movement.amphibious: basic out of the water, rises and dives to the next point in it
class AmphibiousMoveControl : public BasicMoveControl {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;
};

// minecraft:movement.generic: walks, or swims where the navigation says so
class GenericMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    static void _swim(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control);
};

// minecraft:movement.skip: a rabbit only moves in hops, with a pause after each landing
class SkipMoveControl : public MoveControlKind {
public:
    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    enum class Hop { None, Regular, Jump, Fast };

    struct HopData {
        float mSpeed;
        float mPower;
        int32_t mDelay;
        // the ticks its viewers draw it over
        int8_t mAnimation;
    };

    static HopData _hopData(const MobActor &mob, Hop hop);

    void _hop(MobActor &mob, MoveControl &control, JumpControl &jumpControl, Hop hop);

    int32_t mDelay = 0;
    bool mWasOnGround = true;
    bool mHopping = false;
    // how it hops along its path
    Hop mPathHop = Hop::Regular;
};

// minecraft:movement.jump: a slime faces where it looks and hops that way after a random delay
class JumpMoveControl : public MoveControlKind {
public:
    explicit JumpMoveControl(const EntityDefinitions::MovementControl &definition);

    void tick(ServerNetworkHandler &owner, MobActor &mob, MoveControl &control, JumpControl &jumpControl) override;

private:
    int32_t _rollDelay() const;

    float mMinimumDelay;
    float mMaximumDelay;
    int32_t mDelay;
};

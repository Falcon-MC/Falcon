#pragma once

#include "World/Actor/Movement/BuoyancySettings.h"

struct PhysicsComponent {
    static constexpr float DEFAULT_GRAVITY = 0.08f;

    static constexpr float LIVING_STEP_HEIGHT = 0.5625f;

    // the speed of the air, the water and the lava for a mob that declares none
    static constexpr float DEFAULT_MEDIUM_SPEED = 0.02f;

    bool mHasGravity = true;
    bool mHasCollision = true;
    bool mPushable = true;
    bool mFloatsInLiquid = true;
    bool mSwims = false;
    bool mClimbsLadders = false;
    bool mClimbsWalls = false;
    // minecraft:block_climber: keeps the scaffolding and ascendable block flags
    bool mBlockClimber = false;
    // mobs move with vertical speed first, gravity and drag after: a 0.42 jump climbs a full block;
    // other actors apply both before moving
    bool mGravityAfterMove = false;
    float mGravity = DEFAULT_GRAVITY;
    float mStepHeight = LIVING_STEP_HEIGHT;
    // the minecraft:bounciness, friction_modifier and air_drag_modifier attributes: an actor declaring one moves
    // with the game's MobMovementFriction factors after the move
    bool mDefinitionFriction = false;
    float mBounciness = 0.0f;
    float mFrictionModifier = 1.0f;
    float mAirDragModifier = 1.0f;
    bool mUniformAirDrag = false;
    // navigation can_walk_in_lava: in lava the game drops the lava drag for ground friction; without can_sink
    // there is no gravity either and the mob holds its height
    bool mWalksInLava = false;
    bool mSinksInLava = true;
    // minecraft:flying_speed, underwater_movement and lava_movement: what one tick of travel adds at full input
    float mAirSpeed = DEFAULT_MEDIUM_SPEED;
    float mUnderwaterSpeed = DEFAULT_MEDIUM_SPEED;
    float mLavaSpeed = DEFAULT_MEDIUM_SPEED;
    BuoyancySettings mBuoyancy;
};

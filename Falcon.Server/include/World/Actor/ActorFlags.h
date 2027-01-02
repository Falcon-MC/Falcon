#pragma once

#include <cstdint>

enum class ActorFlag : int {
    OnFire = 0,
    Sneaking = 1,
    Riding = 2,
    Sprinting = 3,
    UsingItem = 4,
    Invisible = 5,
    InLove = 7,
    Saddled = 8,
    Powered = 9,
    Ignited = 10,
    Baby = 11,
    // an arrow shot at full draw leaves a trail
    Critical = 13,
    CanShowName = 14,
    Silent = 17,
    // a spider pushed against a wall on its way somewhere
    WallClimbing = 18,
    CanClimb = 19,
    CanWalk = 22,
    // a pet lying on its owner's bed
    Resting = 23,
    Sitting = 24,
    Angry = 25,
    Interested = 26,
    Tamed = 28,
    Charged = 27,
    Leashed = 30,
    Sheared = 31,
    Gliding = 32,
    Moving = 34,
    Breathing = 35,
    Chested = 36,
    ShowBottom = 38,
    Rearing = 39,
    Shaking = 40,
    Casting = 42,
    Charging = 43,
    WasdControlled = 44,
    CanPowerJump = 45,
    CanDash = 46,
    HasCollision = 48,
    HasGravity = 49,
    Dancing = 51,
    // a thrown trident shows the glint of its enchantments, and turns its shaft on its way back
    Enchanted = 52,
    ReturnTrident = 53,
    SpinAttack = 56,
    Swimming = 57,
    Bribed = 58,
    Pregnant = 59,
    LayingEgg = 60,
    Scared = 68,
    Sneezing = 65,
    Eating = 63,
    // an ocelot a player won over with fish
    Trusting = 66,
    Rolling = 67,
    LyingDown = 64,
    // set for minecraft:block_climber: scaffolding at the feet layer, then the layer below
    InScaffolding = 69,
    OverScaffolding = 70,
    Blocking = 72,
    TransitionBlocking = 73,
    BlockedUsingShield = 74,
    BlockedUsingDamagedShield = 75,
    Sleeping = 76,
    // a player asked a sleeping villager to get up
    WantsToWake = 77,
    // a trader holds up what it would give for the item a player holds
    TradeInterest = 78,
    // at a door, minecraft:annotation.break_door
    BreakingObstruction = 80,
    IsIllagerCaptain = 82,
    Stunned = 83,
    Roaring = 84,
    DelayedAttacking = 85,
    FacingTargetToRangeAttack = 88,
    Stalking = 91,
    // read by Player.isEmoting
    Emoting = 92,
    Celebrating = 93,
    Admiring = 94,
    CelebratingSpecial = 95,
    PlayingDead = 98,
    // the same layers: scaffolding resting on something, or powder snow the actor stands on
    InAscendingBlock = 99,
    OverDescendingBlock = 100,
    Croaking = 101,
    EatingMob = 102,
    JumpGoalJump = 103,
    Emerging = 104,
    Sniffing = 105,
    Digging = 106,
    SonicBoom = 107,
    HasDashCooldown = 108,
    PushTowardsClosestSpace = 109,
    Crawling = 114,
    TimerFlag1 = 115,
    TimerFlag2 = 116,
    TimerFlag3 = 117,
    BodyRotationBlocked = 118,
    RendersWhenInvisible = 119,
    RotationAxisAligned = 120,
    Collidable = 121,
    WasdFreeCameraControlled = 122,
    DoesServerAuthOnlyDismount = 123,
    BodyRotationAlwaysFollowsHead = 124,
    CanUseVerticalMovementAction = 125,
    UsesLegacyFriction = 127,
    NameplateDepthTested = 129,
};

class ActorFlags {
public:
    // the three flag words: data ids 0, 92 and 139
    static const int32_t FLAGS_DATA_ID = 0;
    // the flag words go out as data 0, 92 and 139
    static const int32_t FLAGS_2_DATA_ID = 92;
    static const int32_t FLAGS_3_DATA_ID = 139;
    static const int32_t VARIANT_DATA_ID = 2;
    static const int32_t COLOR_DATA_ID = 3;
    static const int32_t OWNER_DATA_ID = 5;
    static const int32_t TARGET_DATA_ID = 6;
    static const int32_t JUMP_DURATION_DATA_ID = 10;
    // how far each paddle of a boat has rowed
    static const int32_t ROW_TIME_LEFT_DATA_ID = 13;
    static const int32_t ROW_TIME_RIGHT_DATA_ID = 14;
    static const int32_t CARRIED_BLOCK_DATA_ID = 23;
    static const int32_t SCALE_DATA_ID = 38;
    static const int32_t MARK_VARIANT_DATA_ID = 43;
    static const int32_t CONTAINER_SIZE_DATA_ID = 45;
    static const int32_t CONTAINER_STRENGTH_DATA_ID = 46;
    static const int32_t STRENGTH_DATA_ID = 75;
    static const int32_t MAX_STRENGTH_DATA_ID = 76;
    static const int32_t ALWAYS_SHOW_NAME_TAG_DATA_ID = 81;
    static const int32_t SCORE_TAG_DATA_ID = 84;
    static const int32_t EATING_COUNTER_DATA_ID = 91;
    static const int32_t PLAYER_FLAGS_DATA_ID = 26;
    static const int32_t BED_POSITION_DATA_ID = 28;
    static const int32_t BED_ENTER_POSITION_DATA_ID = 133;
    static const int32_t WIDTH_DATA_ID = 53;
    static const int32_t HEIGHT_DATA_ID = 54;
    static const int32_t FUSE_LENGTH_DATA_ID = 55;
    static const int32_t AIR_SUPPLY_DATA_ID = 7;
    static const int32_t AIR_SUPPLY_MAX_DATA_ID = 42;
    static const int32_t VISIBLE_MOB_EFFECTS_DATA_ID = 131;
    static const int32_t NAMEPLATE_RENDER_DISTANCE_DATA_ID = 140;
    static const int8_t PLAYER_FLAG_SLEEP = 0x2;

    void set(ActorFlag flag, bool value);

    bool get(ActorFlag flag) const;

    int64_t getLowBits() const {
        return mBits[0];
    }

    int64_t getHighBits() const {
        return mBits[1];
    }

    int64_t getExtendedBits() const {
        return mBits[2];
    }

    void applyPlayerDefaults();

    bool operator==(const ActorFlags &other) const = default;

private:
    int64_t mBits[3] = {0, 0, 0};
};

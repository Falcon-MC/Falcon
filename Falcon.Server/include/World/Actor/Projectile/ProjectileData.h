#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "Protocol/Types/ItemStack.h"

#include <cstdint>
#include <optional>

struct ProjectileData {
    int32_t mPotionId = -1;
    bool mCritical = false;
    // a script gave it its speed: nobody threw it
    bool mShotByScript = false;
    int32_t mPowerLevel = 0;
    int32_t mPunchLevel = 0;
    int32_t mFlameTicks = 0;
    int32_t mLoyaltyLevel = 0;
    int32_t mImpalingLevel = 0;
    int32_t mPiercingLevel = 0;
    // the hits it takes to use the projectile up: each level of piercing adds one
    int32_t mHitsLeft = 1;
    int32_t mLootingLevel = 0;
    // a loyal trident on its way back flies through everything
    bool mReturning = false;
    int32_t mReturnTicks = 0;
    // the impact damage is done: no other actor is met, unless the projectile has several targets
    bool mDamageDone = false;
    // what a player shot and what was sent back can hit its owner, once it has left it
    bool mHitsOwner = false;
    bool mLeftOwner = false;
    // the actor that turned it away last, which it no longer meets
    int64_t mReflectedBy = -1;
    // a hit on a player waits for the punch that may send the projectile back
    struct WaitingHit {
        uint64_t mTargetRuntimeId = 0;
        Vector3f mPosition;
        Vector3f mMotion;
        int32_t mTicks = 0;
    };
    std::optional<WaitingHit> mWaitingHit;
    // arrows and tridents planted in a block: they stay until picked up, the block goes, or 1200 ticks pass
    bool mStuck = false;
    int32_t mStuckTicks = 0;
    Vector3i mStuckBlock;
    // the point it struck: it stays while that point is inside the block's shape
    Vector3f mStuckAt;
    // where the move of the current tick began; unset before the first move
    std::optional<Vector3f> mMoveStart;
    bool mPickupCreativeOnly = false;
    ItemStack mPickupItem;
    int32_t mFavoredSlot = -1;
    Tag mFireworkData;
    int32_t mFireworkLifetime = 0;
    int32_t mFireworkAge = 0;
    bool mFireworkAttached = false;
    // a hit that fires a definition event leaves the projectile in place a tick, for the event to run
    bool mHeldAfterHit = false;
    // a thrown potion's contents
    int32_t mThrownPotionId = 0;
};

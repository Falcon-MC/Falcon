#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "Protocol/Types/ItemStack.h"

#include <cstdint>
#include <optional>

struct ProjectileData {
    int32_t mPotionId = -1;
    float mBaseDamage = 0.0f;
    // impact_damage.damage rolled at launch; unset (-1) scales mBaseDamage by speed instead
    int32_t mImpactDamage = -1;
    bool mCritical = false;
    int32_t mPunchLevel = 0;
    int32_t mFlameTicks = 0;
    int32_t mLoyaltyLevel = 0;
    int32_t mImpalingLevel = 0;
    int32_t mPiercingLevel = 0;
    int32_t mLootingLevel = 0;
    bool mReturning = false;
    bool mHadCollision = false;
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

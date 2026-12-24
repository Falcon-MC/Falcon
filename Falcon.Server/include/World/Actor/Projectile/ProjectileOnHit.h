#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/MobEffect.h"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

// minecraft:projectile on_hit: what the projectile does to whatever it meets, shared by every projectile of a
// definition; an effect the definition leaves out is unset
struct ProjectileOnHit {
    enum class DifficultyRandomization : uint8_t { None, Additive, Multiplicative };

    struct ImpactDamage {
        float mMinimum = 0.0f;
        float mMaximum = 0.0f;
        // what each block per tick of speed adds
        float mPowerMultiplier = 0.0f;
        DifficultyRandomization mRandomization = DifficultyRandomization::None;
        // the one kind of actor it hurts, the others take a hit for nothing; empty for any
        std::string mFilter;
        bool mCatchFire = false;
        bool mKnockback = false;
        bool mCeiled = false;
        bool mDestroyOnHit = false;
        bool mDestroyRequiresDamage = true;
        bool mPushesBlocking = false;
        int32_t mMinimumCritical = 0;
        int32_t mMaximumCritical = std::numeric_limits<int32_t>::max();
    };

    struct ArrowEffect {
        bool mOnBlocking = false;
    };

    struct CatchFire {
        bool mNeedsGriefing = false;
    };

    struct Effect {
        MobEffectId mId = MobEffectId::Speed;
        int32_t mAmplifier = 0;
        // by difficulty, peaceful first
        std::array<int32_t, 4> mDurations{};
    };

    struct Freeze {
        float mSize = 0.0f;
        bool mSphere = false;
        bool mSnapped = false;
    };

    // the experience is below the maximum
    struct GrantXp {
        int32_t mMinimum = 0;
        int32_t mMaximum = 0;
    };

    struct ParticleOnHit {
        int32_t mType = 0;
        int32_t mCount = 1;
        bool mOnActor = false;
        bool mOnOther = false;
    };

    struct AoeCloud {
        int32_t mPotionId = -1;
        float mRadius = 0.0f;
        float mRadiusOnUse = -1.0f;
        int32_t mDuration = 0;
        int32_t mReapplicationDelay = 0;
        int32_t mParticle = 0;
        bool mAffectsOwner = true;
    };

    struct SpawnChance {
        std::string mIdentifier;
        bool mBaby = false;
        float mFirstChance = 0.0f;
        int32_t mFirstCount = 0;
        // rolled once the first one is won: this many instead
        float mSecondChance = 0.0f;
        int32_t mSecondCount = 0;
    };

    struct StickInGround {
        int32_t mShakeTicks = 0;
    };

    std::optional<ArrowEffect> mArrowEffect;
    std::optional<CatchFire> mCatchFire;
    bool mDousesFire = false;
    std::optional<Freeze> mFreeze;
    std::optional<GrantXp> mGrantXp;
    std::optional<ImpactDamage> mImpactDamage;
    std::vector<Effect> mMobEffects;
    std::optional<ParticleOnHit> mParticle;
    bool mRemoved = false;
    std::optional<AoeCloud> mAoeCloud;
    std::optional<SpawnChance> mSpawnChance;
    std::optional<StickInGround> mStickInGround;
    bool mTeleportsOwner = false;
    bool mThrownPotionEffect = false;
    bool mWindBurst = false;

    static ProjectileOnHit read(const json::Value &onHit);
};

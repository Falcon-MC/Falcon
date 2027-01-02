#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <optional>
#include <string>
#include <vector>

class Actor;

// Absorbed: a worn minecraft:damage_absorption item took the whole hit; it lands like a dealt one, health and
// armor untouched
enum class DamageResult { Ignored, Blocked, Dealt, Absorbed };

class ActorDamageSource {
public:
    static ActorDamageSource environment(const std::string &deathMessageKey, const std::string &victimName) {
        ActorDamageSource source;
        source.mDeathMessageKey = deathMessageKey;
        source.mDeathMessageParameters = {victimName};
        return source;
    }

    static ActorDamageSource attack(const std::string &deathMessageKey, const std::string &victimName, Actor &attacker,
                                    const std::string &attackerName, const Vector3f &origin) {
        ActorDamageSource source;
        source.mDeathMessageKey = deathMessageKey;
        source.mDeathMessageParameters = {victimName, attackerName};
        source.mAttacker = &attacker;
        source.mOrigin = origin;
        return source;
    }

    ActorDamageSource &fromBlock(std::optional<Vector3i> block) {
        mBlock = block;
        return *this;
    }

    ActorDamageSource &fromOrigin(const Vector3f &origin) {
        mOrigin = origin;
        return *this;
    }

    // a projectile pushes by itself, along its flight
    ActorDamageSource &asProjectile() {
        mProjectile = true;
        mKnocksBack = false;
        return *this;
    }

    ActorDamageSource &withArmorEfficiency(float efficiency) {
        mArmorEfficiency = efficiency;
        return *this;
    }

    // a cause the death message does not tell: minecraft:area_attack overrides the message of its cause
    ActorDamageSource &withCause(const std::string &cause) {
        mCause = cause;
        return *this;
    }

    ActorDamageSource &withDamager(Actor *damager) {
        mDamager = damager;
        return *this;
    }

    // sprinting counts for one level, each level of the knockback enchantment for 1.15
    ActorDamageSource &withKnockbackLevel(float level) {
        mKnockbackLevel = level;
        return *this;
    }

    // whoever hurts pushes by itself, or not at all
    ActorDamageSource &withoutKnockback() {
        mKnocksBack = false;
        return *this;
    }

    // a projectile hurting by the difficulty as its mob's own hit does: impact_damage scale_damage_with_difficulty
    ActorDamageSource &scalingWithDifficulty(bool scales) {
        mScalesWithDifficulty = scales;
        return *this;
    }

    // who the one hurt is pushed away from, and whose knockback rules count
    Actor *getPusher() const {
        return mDamager == nullptr || (mPushesFromAttacker && mAttacker != nullptr) ? mAttacker : mDamager;
    }

    std::string mDeathMessageKey;
    std::string mCause;
    std::vector<std::string> mDeathMessageParameters;
    Actor *mAttacker = nullptr;
    Actor *mDamager = nullptr;
    std::optional<Vector3f> mOrigin;
    std::optional<Vector3i> mBlock;
    bool mProjectile = false;
    bool mScalesWithDifficulty = false;
    // an arrow or a thrown item pushes away from who sent it, wherever it hits
    bool mPushesFromAttacker = false;
    float mArmorEfficiency = 1.0f;
    // the one hurt is pushed away from whoever or whatever hurts it
    bool mKnocksBack = true;
    float mKnockbackLevel = 0.0f;
};

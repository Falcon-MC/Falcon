#include "World/Actor/Projectile/ProjectileOnHit.h"

#include "World/Actor/Projectile/ProjectileComponent.h"

#include <algorithm>
#include <memory>

namespace {
    const float TICKS_PER_SECOND = 20.0f;
    const char *const NAMESPACE = "minecraft:";
    const char *const DEFAULT_CLOUD_PARTICLE = "mobspellambient";

    bool isSet(const json::Value *value) {
        return value != nullptr && value->mType != json::Value::Type::Null;
    }

    bool flag(const json::Value &object, const char *key, bool fallback = false) {
        const json::Value *value = object.get(key);
        return value == nullptr ? fallback : value->boolean(fallback);
    }

    float number(const json::Value &object, const char *key, float fallback = 0.0f) {
        const json::Value *value = object.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    int32_t integer(const json::Value &object, const char *key, int32_t fallback = 0) {
        const json::Value *value = object.get(key);
        return value == nullptr ? fallback : value->integer(fallback);
    }

    std::string text(const json::Value &object, const char *key) {
        const json::Value *value = object.get(key);
        return value == nullptr ? std::string() : value->string();
    }

    std::string namespaced(const std::string &identifier) {
        return identifier.empty() || identifier.find(':') != std::string::npos ? identifier : NAMESPACE + identifier;
    }

    ProjectileOnHit::ImpactDamage readImpactDamage(const json::Value &object) {
        ProjectileOnHit::ImpactDamage impact;
        const json::Value *damage = object.get("damage");
        if (damage != nullptr && damage->isNumber()) {
            impact.mMinimum = impact.mMaximum = (float) damage->number();
        } else if (damage != nullptr && damage->isArray() && damage->mArray.size() == 2) {
            impact.mMinimum = (float) damage->mArray[0]->number();
            impact.mMaximum = (float) damage->mArray[1]->number();
        } else if (damage != nullptr) {
            impact.mMinimum = number(*damage, "min");
            impact.mMaximum = number(*damage, "max", impact.mMinimum);
        }

        const std::string randomization = text(object, "difficulty_randomization");
        if (randomization == "additive")
            impact.mRandomization = ProjectileOnHit::DifficultyRandomization::Additive;
        else if (randomization == "multiplicative")
            impact.mRandomization = ProjectileOnHit::DifficultyRandomization::Multiplicative;

        impact.mPowerMultiplier = number(object, "power_multiplier");
        impact.mFilter = namespaced(text(object, "filter"));
        impact.mCatchFire = flag(object, "catch_fire");
        impact.mKnockback = flag(object, "knockback");
        impact.mCeiled = flag(object, "ceil_pre_critical_damage");
        impact.mDestroyOnHit = flag(object, "destroy_on_hit");
        impact.mDestroyRequiresDamage = flag(object, "destroy_on_hit_requires_damage", true);
        impact.mPushesBlocking = flag(object, "apply_knockback_to_blocking_targets");
        impact.mMinimumCritical = integer(object, "min_critical_damage", impact.mMinimumCritical);
        impact.mMaximumCritical = integer(object, "max_critical_damage", impact.mMaximumCritical);
        return impact;
    }

    void readMobEffect(const json::Value &object, std::vector<ProjectileOnHit::Effect> &effects) {
        ProjectileOnHit::Effect effect;
        if (!parseDefinitionMobEffect(text(object, "effect"), effect.mId))
            return;

        effect.mAmplifier = integer(object, "amplifier");
        const int32_t duration = integer(object, "duration");
        effect.mDurations = {duration, integer(object, "durationeasy", duration),
                             integer(object, "durationnormal", duration), integer(object, "durationhard", duration)};
        effects.push_back(effect);
    }

    ProjectileOnHit::AoeCloud readAoeCloud(const json::Value &object) {
        ProjectileOnHit::AoeCloud cloud;
        cloud.mPotionId = integer(object, "potion", cloud.mPotionId);
        cloud.mRadius = number(object, "radius");
        cloud.mRadiusOnUse = number(object, "radius_on_use", cloud.mRadiusOnUse);
        // in seconds, the reapplication delay in ticks
        cloud.mDuration = std::max(0, integer(object, "duration")) * (int32_t) TICKS_PER_SECOND;
        cloud.mReapplicationDelay = integer(object, "reapplication_delay");
        const std::string particle = text(object, "particle");
        cloud.mParticle = ProjectileComponent::particleType(particle.empty() ? DEFAULT_CLOUD_PARTICLE : particle);
        cloud.mAffectsOwner = flag(object, "affect_owner", true);
        return cloud;
    }

    ProjectileOnHit::SpawnChance readSpawnChance(const json::Value &object) {
        ProjectileOnHit::SpawnChance spawn;
        spawn.mIdentifier = namespaced(text(object, "spawn_definition"));
        spawn.mBaby = flag(object, "spawn_baby");
        spawn.mFirstChance = number(object, "first_spawn_chance");
        spawn.mFirstCount = integer(object, "first_spawn_count");
        spawn.mSecondChance = number(object, "second_spawn_chance");
        spawn.mSecondCount = integer(object, "second_spawn_count");
        return spawn;
    }
}

ProjectileOnHit ProjectileOnHit::read(const json::Value &onHit) {
    ProjectileOnHit result;
    if (const json::Value *arrow = onHit.get("arrow_effect"); isSet(arrow))
        result.mArrowEffect = ArrowEffect{flag(*arrow, "apply_effect_to_blocking_targets")};
    if (const json::Value *fire = onHit.get("catch_fire"); isSet(fire))
        result.mCatchFire = CatchFire{flag(*fire, "fire_affected_by_griefing")};
    result.mDousesFire = isSet(onHit.get("douse_fire"));
    if (const json::Value *freeze = onHit.get("freeze_on_hit"); isSet(freeze))
        result.mFreeze = Freeze{number(*freeze, "size"), text(*freeze, "shape") == "sphere",
                                flag(*freeze, "snap_to_block")};
    if (const json::Value *xp = onHit.get("grant_xp"); isSet(xp))
        result.mGrantXp = xp->isNumber() ? GrantXp{xp->integer(), xp->integer()}
                                         : GrantXp{integer(*xp, "minXP"), integer(*xp, "maxXP")};
    if (const json::Value *impact = onHit.get("impact_damage"); isSet(impact))
        result.mImpactDamage = readImpactDamage(*impact);
    if (const json::Value *mobEffect = onHit.get("mob_effect"); isSet(mobEffect)) {
        const json::Value *effects = mobEffect->get("effects");
        if (effects == nullptr) {
            readMobEffect(*mobEffect, result.mMobEffects);
        } else {
            for (const std::unique_ptr<json::Value> &effect: effects->mArray)
                readMobEffect(*effect, result.mMobEffects);
        }
    }
    if (const json::Value *particle = onHit.get("particle_on_hit"); isSet(particle))
        result.mParticle = ParticleOnHit{ProjectileComponent::particleType(text(*particle, "particle_type")),
                                         integer(*particle, "num_particles", 1), flag(*particle, "on_entity_hit"),
                                         flag(*particle, "on_other_hit")};
    result.mRemoved = isSet(onHit.get("remove_on_hit"));
    if (const json::Value *cloud = onHit.get("spawn_aoe_cloud"); isSet(cloud))
        result.mAoeCloud = readAoeCloud(*cloud);
    if (const json::Value *spawn = onHit.get("spawn_chance"); isSet(spawn))
        result.mSpawnChance = readSpawnChance(*spawn);
    if (const json::Value *stick = onHit.get("stick_in_ground"); isSet(stick))
        result.mStickInGround = StickInGround{(int32_t) (number(*stick, "shake_time") * TICKS_PER_SECOND)};
    result.mTeleportsOwner = isSet(onHit.get("teleport_owner"));
    result.mThrownPotionEffect = isSet(onHit.get("thrown_potion_effect"));
    result.mWindBurst = isSet(onHit.get("wind_burst_on_hit"));
    return result;
}

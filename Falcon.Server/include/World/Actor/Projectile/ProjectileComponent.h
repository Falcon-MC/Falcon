#pragma once

#include "Core/Json/Json.h"
#include "World/Actor/Projectile/ProjectileData.h"
#include "World/Level/LevelSoundEventIds.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Actor;
class ServerActor;
class ServerNetworkHandler;
struct CustomActorDefinition;
struct ProjectileOnHit;

// minecraft:projectile as one entity carries it, and its flight; scripts read and change it through
// EntityProjectileComponent
struct ProjectileComponent {
    static constexpr bool in_place_delete = true;

    // the loader's default particle
    static constexpr int32_t PARTICLE_ICON_CRACK = 14;
    // the entity format that brought scale_damage_with_difficulty and death_message_override to impact_damage
    static constexpr std::array<int32_t, 3> IMPACT_DAMAGE_FORMAT{1, 26, 70};

    // should_bounce: "no", "if_invulnerable", "if_no_damage_dealt"
    enum class Bounce : uint8_t { No = 0, IfInvulnerable = 1, IfNoDamageDealt = 2 };

    // defaults of the definition loader
    float mGravity = 0.05f;
    float mInertia = 0.99f;
    float mLiquidInertia = 0.6f;
    float mOnFireTime = 5.0f;
    float mPower = 1.3f;
    // degrees added to the shooter's pitch at launch, negative aims higher
    float mAngleOffset = 0.0f;
    // the launch spread: uncertainty_base less difficulty times uncertainty_multiplier
    float mUncertaintyBase = 0.0f;
    float mUncertaintyMultiplier = 0.0f;
    bool mCatchFire = false;
    // water stops it as a block would: the ice bomb freezes the surface it lands on
    bool mHitWater = false;
    bool mCritParticleOnHurt = false;
    bool mDestroyOnHurt = false;
    bool mLightning = false;
    bool mStopOnHurt = false;
    // steers toward the shooter's target instead of flying straight
    bool mHoming = false;
    // a melee hit sends it back where the attacker looks, once reflect_immunity has passed
    bool mReflectOnHurt = false;
    float mReflectImmunity = 0.0f;
    Bounce mShouldBounce = Bounce::No;
    // off: it stops at the first thing it meets, and once it dealt its damage it meets no other actor
    bool mMultipleTargets = false;
    // full identifiers of what it flies through
    std::vector<std::string> mIgnoredEntities;
    // null when the definition has no on_hit
    std::shared_ptr<const ProjectileOnHit> mOnHit;
    // LevelSoundEvent numbers, UNDEFINED for none
    int32_t mHitSound = LevelSoundEventIds::UNDEFINED;
    int32_t mHitGroundSound = LevelSoundEventIds::UNDEFINED;
    // ParticleType; 0 has no name, scripts read it as undefined
    int32_t mParticle = PARTICLE_ICON_CRACK;
    // on_hit impact_damage, both read from format 1.26.70 on: a mob's projectile hurts a player by the difficulty, as
    // its own hit does; the death message key that replaces the projectile's
    bool mScalesWithDifficulty = false;
    std::string mDeathMessageOverride;

    // the flight: settings from a definition or a script leave it alone
    ProjectileData mData;
    // the settings are read from the definition on first use, not at creation: most actors never need them
    bool mSettingsRead = false;

    // the settings of `settings`, the flight kept
    void setSettings(const ProjectileComponent &settings);

    // impact_damage fields an older definition does not have are left off
    static ProjectileComponent read(const json::Value &component, bool currentFormat);

    // ParticleType by its exact name, 0 for any other name
    static int32_t particleType(const std::string &name);

    // the name of a ParticleType, empty for 0 or an unknown type
    static const char *particleName(int32_t type);

    // the entity's own definition: a behavior pack one first, else the vanilla one; false when it has none
    static bool find(const std::string &identifier, const CustomActorDefinition *custom, ProjectileComponent &out);

    // as find, after the projectile's minecraft:entity_spawned event added its group for that shooter: arrow.json
    // player_arrow, player_crossbow_arrow
    static bool findSpawned(ServerNetworkHandler &owner, const ServerActor &projectile, const Actor &shooter,
                            ProjectileComponent &out);

    // the group minecraft:entity_spawned adds to the definition, the shooter as other; null when none
    static const json::Value *spawnedGroup(ServerNetworkHandler &owner, const json::Value &definition,
                                           const ServerActor &self, const Actor &shooter);
};

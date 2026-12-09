#pragma once

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/SizedActor.h"

class ProjectileActor : public SizedActor {
public:
    static constexpr float DEFAULT_GRAVITY = 0.05f;

    ProjectileActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : SizedActor(runtimeId, identifier, size, true) {
        _addKind<ProjectileFlagComponent>();
    }

    virtual float getGravity() const {
        return DEFAULT_GRAVITY;
    }

    virtual float getInertia() const {
        return 1.0f;
    }

    // never hits its shooter, however long it flies through its box
    virtual bool passesThroughOwner() const {
        return false;
    }

    // the motion of this tick in place of gravity and inertia; false to fly as any projectile
    virtual bool steer(ServerNetworkHandler &owner, Vector3f &motion) {
        (void) owner;
        (void) motion;
        return false;
    }

    // the tick's move is done
    virtual void afterMove(ServerNetworkHandler &owner) {
        (void) owner;
    }

    // a melee hit: destroy_on_hurt removes it, reflect_on_hurt sends it back where the attacker looks;
    // false when the hit does nothing to it
    bool onMeleeHit(ServerNetworkHandler &owner, Actor &attacker);

    // the projectile flies back along that direction and now belongs to the attacker
    virtual void reflect(Actor &attacker, const Vector3f &direction);

protected:
    // the class physics stand in for a missing definition
    ProjectileComponent _undefinedProjectileComponent() const override {
        ProjectileComponent component;
        component.mGravity = getGravity();
        component.mInertia = getInertia();
        return component;
    }
};

class ThrownProjectileActor : public ProjectileActor {
public:
    ThrownProjectileActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : ProjectileActor(runtimeId, identifier, size) {}

    float getGravity() const override {
        return 0.03f;
    }

    float getInertia() const override {
        return 0.99f;
    }

    virtual bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) {
        (void) owner;
        (void) hitPosition;
        (void) hitPlayer;
        return false;
    }

    virtual bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) {
        (void) owner;
        (void) hitPosition;
        (void) hitActor;
        return false;
    }

    // a hit that fires a definition event leaves the projectile in place a tick, for the event to run
    bool isHeldAfterHit() const {
        const auto *projectile = _findProjectileComponent();
        return projectile != nullptr && projectile->mData.mHeldAfterHit;
    }

    // the tick after a held hit; the projectile is removed after it
    virtual void tickAfterHit(ServerNetworkHandler &owner) {
        (void) owner;
    }

protected:
    void holdAfterHit(const Vector3f &hitPosition) {
        getProjectileData().mHeldAfterHit = true;
        setPosition(hitPosition);
        setMotion(Vector3f(0.0f, 0.0f, 0.0f));
    }
};

struct HomingProjectileState {
    int64_t mTargetId = -1;
    Vector3f mTargetDelta;
    int32_t mFlightSteps = 0;
    // The axis of the current leg. X is 0, Y is 1, Z is 2, and -1 means no axis.
    int32_t mAxis = -1;
};

// minecraft:projectile on_hit, read from the entity's definition: impact_damage, catch_fire, mob_effect,
// particle_on_hit and the minecraft:explode its definition_event adds, as the game applies them
class DefinitionProjectileActor : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;

    // the explosion the hit added goes off now, its fuse being 0
    void tickAfterHit(ServerNetworkHandler &owner) override;

    // a homing projectile takes the shooter's motion and the target to steer to
    void launchAt(ServerNetworkHandler &owner, const Actor &shooter, const Actor &target);

    bool steer(ServerNetworkHandler &owner, Vector3f &motion) override;

    void afterMove(ServerNetworkHandler &owner) override;

    void reflect(Actor &attacker, const Vector3f &direction) override;

    // null until launchAt aimed it
    const HomingProjectileState *getHoming() const {
        return mHoming.get();
    }

protected:
    // what the hit does to the actor or player struck, before anything that removes the projectile
    void _hitTarget(ServerNetworkHandler &owner, const Vector3f &hitPosition, Actor &target);

    // what the hit does wherever it lands: the block set alight, the particle, the sound, the explosion held
    void _hitAnywhere(ServerNetworkHandler &owner, const Vector3f &hitPosition, bool struckActor);

private:
    // null when the target is gone or dead
    static Actor *_homingTarget(ServerNetworkHandler &owner, const HomingProjectileState &homing);

    // the next leg of the flight: one block along an open axis toward the target, never along `axis`
    void _chooseDirection(ServerNetworkHandler &owner, HomingProjectileState &homing, int32_t axis);

    std::unique_ptr<HomingProjectileState> mHoming;
};

class SnowballActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;
};

class IceBallActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;

protected:
    // the game data carries no ice ball definition: thrown at a power of 1
    ProjectileComponent _undefinedProjectileComponent() const override {
        ProjectileComponent component = ThrownProjectileActor::_undefinedProjectileComponent();
        component.mPower = 1.0f;
        return component;
    }

private:
    float _impactDamage() const;
};

class EggActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;

private:
    void _hatchChicks(ServerNetworkHandler &owner, const Vector3f &hitPosition) const;
};

class EnderPearlActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;
};

// the impact damage of its definition, then the wind burst
class WindChargeActor final : public DefinitionProjectileActor {
public:
    using DefinitionProjectileActor::DefinitionProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;

private:
    void _burst(ServerNetworkHandler &owner, Vector3f center);
};

class ExperienceBottleActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;
};

class PotionActor : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    int32_t getPotionId() const {
        const auto *projectile = _findProjectileComponent();
        return projectile == nullptr ? 0 : projectile->mData.mThrownPotionId;
    }

    void setPotionId(int32_t potionId) {
        getProjectileData().mThrownPotionId = potionId;
    }
};

class SplashPotionActor final : public PotionActor {
public:
    using PotionActor::PotionActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;
};

class LingeringPotionActor final : public PotionActor {
public:
    using PotionActor::PotionActor;

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;
};

// flies straight, leaves dragon's breath where it lands (dragon_fireball.json: minecraft:projectile, spawn_aoe_cloud)
class DragonFireballActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    float getGravity() const override {
        return 0.0f;
    }

    float getInertia() const override {
        return 1.0f;
    }

    bool passesThroughOwner() const override {
        return true;
    }

    bool onHit(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerPlayer *hitPlayer) override;

    bool onHitActor(ServerNetworkHandler &owner, const Vector3f &hitPosition, ServerActor &hitActor) override;

private:
    void _burst(ServerNetworkHandler &owner, Vector3f hitPosition);
};

// wither_skull.json, wither_skull_dangerous.json: on_hit gives the actor hit its mob_effect, then the
// definition_event explodes the skull with the minecraft:explode of the group it adds
class WitherSkullActor final : public DefinitionProjectileActor {
public:
    WitherSkullActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size);

    float getGravity() const override {
        return 0.0f;
    }

    float getInertia() const override {
        return 1.0f;
    }

    bool passesThroughOwner() const override {
        return true;
    }

    // minecraft:projectile is_dangerous: the blue skull
    bool isDangerous() const {
        return mDangerous;
    }

private:
    bool mDangerous = false;
};

class ArrowActor : public ProjectileActor {
public:
    ArrowActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : ProjectileActor(runtimeId, identifier, size) {}

    float getInertia() const override {
        return 0.99f;
    }
};

class ThrownTridentActor final : public ArrowActor {
public:
    ThrownTridentActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : ArrowActor(runtimeId, identifier, size) {
        _addKind<ThrownTridentFlagComponent>();
    }
};

class FireworksRocketActor : public ProjectileActor {
public:
    FireworksRocketActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : ProjectileActor(runtimeId, identifier, size) {
        _addKind<FireworksRocketFlagComponent>();
    }

    // not a projectile to the game: the default snow shape
    bool collidesAtSnowLayerLook() const override {
        return false;
    }
};

class ShulkerBulletActor final : public DefinitionProjectileActor {
public:
    using DefinitionProjectileActor::DefinitionProjectileActor;

    bool hasGravity() const override {
        return false;
    }
};

#define FALCON_REGISTER_PROJECTILE(type, tag, identifier, width, height)                                               \
    static const ActorClassRegistry::Registration gActorRegistration##tag(                                             \
            (identifier), [](uint64_t runtimeId, const std::string &actorIdentifier) -> std::unique_ptr<ServerActor> { \
                return std::make_unique<type>(runtimeId, actorIdentifier, ActorSize{width, height});                   \
            })

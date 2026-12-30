#pragma once

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/SizedActor.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>

class ProjectileActor : public SizedActor {
public:
    static constexpr float DEFAULT_GRAVITY = 0.05f;

    ProjectileActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : SizedActor(runtimeId, identifier, size, true) {
        _addKind<ProjectileFlagComponent>();
    }

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    virtual float getGravity() const {
        return DEFAULT_GRAVITY;
    }

    virtual float getInertia() const {
        return 1.0f;
    }

    // met by the other projectiles, which fly through an arrow or a snowball
    virtual bool isPickable() const {
        return false;
    }

    virtual int32_t getMostTicks() const {
        return std::numeric_limits<int32_t>::max();
    }

    // how much larger the boxes on its way are to it: nothing for its first ticks, then up to 0.3
    static float reachMargin(const ServerActor &projectile) {
        return std::clamp((float) (projectile.getLifetimeTicks() - 3) * 0.05f, 0.0f, 0.3f);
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
};

struct HomingProjectileState {
    int64_t mTargetId = -1;
    Vector3f mTargetDelta;
    int32_t mFlightSteps = 0;
    // The axis of the current leg. X is 0, Y is 1, Z is 2, and -1 means no axis.
    int32_t mAxis = -1;
};

// flies as its definition says, homing or straight
class DefinitionProjectileActor : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;

    // a homing projectile takes the shooter's motion and the target to steer to
    void launchAt(ServerNetworkHandler &owner, const Actor &shooter, const Actor &target);

    bool steer(ServerNetworkHandler &owner, Vector3f &motion) override;

    void afterMove(ServerNetworkHandler &owner) override;

    void reflect(Actor &attacker, const Vector3f &direction) override;

    // null until launchAt aimed it
    const HomingProjectileState *getHoming() const {
        return mHoming.get();
    }

private:
    // null when the target is gone or dead
    static Actor *_homingTarget(ServerNetworkHandler &owner, const HomingProjectileState &homing);

    // the next leg of the flight: one block along an open axis toward the target, never along `axis`
    void _chooseDirection(ServerNetworkHandler &owner, HomingProjectileState &homing, int32_t axis);

    std::unique_ptr<HomingProjectileState> mHoming;
};

// a fireball, a wind charge: other projectiles meet it, and send it back
class PickableProjectileActor : public DefinitionProjectileActor {
public:
    using DefinitionProjectileActor::DefinitionProjectileActor;

    bool isPickable() const override {
        return true;
    }
};

class EnderPearlActor final : public ThrownProjectileActor {
public:
    using ThrownProjectileActor::ThrownProjectileActor;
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

class WitherSkullActor final : public PickableProjectileActor {
public:
    WitherSkullActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size);

    float getGravity() const override {
        return 0.0f;
    }

    float getInertia() const override {
        return 1.0f;
    }

    int32_t getMostTicks() const override {
        return 200;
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
    static constexpr int32_t ITEM_DATA_ID = 16;

    FireworksRocketActor(uint64_t runtimeId, const std::string &identifier, const ActorSize &size)
            : ProjectileActor(runtimeId, identifier, size) {
        _addKind<FireworksRocketFlagComponent>();
    }

    void setShotDirection(const Vector3f &direction);
    void fillSpawnMetadata(EntityDataMap &metadata) const override;
    bool moveCrossbowShot(Level &level);
    void damageFromCrossbowBlast(ServerNetworkHandler &owner, Level &level);

    // not a projectile to the game: the default snow shape
    bool collidesAtSnowLayerLook() const override {
        return false;
    }

private:
    std::optional<Vector3f> mShotDirection;
};

class ShulkerBulletActor final : public PickableProjectileActor {
public:
    using PickableProjectileActor::PickableProjectileActor;

    bool hasGravity() const override {
        return false;
    }
};

#define FALCON_REGISTER_PROJECTILE(type, tag, identifier, width, height)                                               \
    static const ActorClassRegistry::Registration gActorRegistration##tag(                                             \
            (identifier), [](uint64_t runtimeId, const std::string &actorIdentifier) -> std::unique_ptr<ServerActor> { \
                return std::make_unique<type>(runtimeId, actorIdentifier, ActorSize{width, height});                   \
            })

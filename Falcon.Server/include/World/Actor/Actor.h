#pragma once

#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/AABBDimensionsComponent.h"
#include "World/Actor/Component/ActorCollisionStateComponent.h"
#include "World/Actor/Component/ActorCombatComponent.h"
#include "World/Actor/Component/ActorHeadRotationComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/ActorLifetimeComponent.h"
#include "World/Actor/Component/ActorMetadataComponent.h"
#include "World/Actor/Component/ActorPortalComponent.h"
#include "World/Actor/Component/ActorRideComponent.h"
#include "World/Actor/Component/ActorRotationComponent.h"
#include "World/Actor/Component/ActorUniqueIDComponent.h"
#include "World/Actor/Component/DimensionTypeComponent.h"
#include "World/Actor/Component/MobBodyRotationComponent.h"
#include "World/Actor/Component/RuntimeIDComponent.h"
#include "World/Actor/Component/StateVectorComponent.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ExperienceManager.h"
#include "Core/Math/Vector3f.h"
#include "Core/NBT/Tag.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Vibration/MovementGameEvents.h"
#include "Protocol/Types/ItemStack.h"

#include <entt/entity/fwd.hpp>

#include <cstdint>
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

enum class Difficulty : int;
class EventBus;
class ServerNetworkHandler;
class Level;
class PortalBlock;

// the EntityHealCause values
enum class HealCause { Heal, Regeneration, SelfHeal, TotemOfUndying };

class Actor {
public:
    explicit Actor(uint64_t runtimeId);
    Actor(const Actor &) = delete;
    Actor &operator=(const Actor &) = delete;

    virtual ~Actor();

    // whether this address holds an actor now: plugins keep raw actor handles across ticks
    static bool exists(const Actor *actor);

    virtual const char *getIdentifier() const = 0;

    virtual std::string getName() const;

    virtual bool isPlayer() const {
        return false;
    }

    // the kind tags of ActorKindComponents.h, on the actor's entity in or out of a world: no cast needed
    template <typename Kind>
    bool hasKind() const;

    // falling blocks and actors with can_stand_on_powder_snow or leather boots
    virtual bool canStandOnPowderSnow() const {
        return false;
    }

    // added to the knockback resistance attribute by the armor worn
    virtual float getArmorKnockbackResistance() const {
        return 0.0f;
    }

    // item entities and projectiles meet a snow layer at its look
    virtual bool collidesAtSnowLayerLook() const {
        return false;
    }

    // every minecart: the actors detector rails sense
    virtual bool isMinecart() const {
        return false;
    }

    // AutonomousActorComponent: a player keeps it once sent, out of the actor range too
    virtual bool isAutonomous() const {
        return false;
    }

    bool catchFireFrom(const Actor &attacker, Difficulty difficulty);

    // minecraft:block_movement_slowdown_immunity: the block leaves this actor's speed alone
    virtual bool ignoresMovementSlowdown(const std::string &blockName) const {
        (void) blockName;
        return false;
    }

    uint64_t getRuntimeId() const {
        return mRuntimeIdComponent->mRuntimeId;
    }

    int64_t getUniqueId() const {
        return mUniqueIdComponent->mActorUniqueId;
    }

    void setUniqueId(int64_t uniqueId) {
        mUniqueIdComponent->mActorUniqueId = uniqueId;
    }

    bool hasAssignedUniqueId() const {
        return getUniqueId() != (int64_t) getRuntimeId();
    }

    const Vector3f &getPosition() const {
        return mStateVector->mPosition;
    }

    void setPosition(const Vector3f &position) {
        mStateVector->mPosition = position;
    }

    void teleport(const Vector3f &position);

    DimensionType getDimension() const {
        return mDimensionType->mDimensionType;
    }

    void setDimension(DimensionType dimension);

    uint32_t getWorldId() const {
        return mWorldId;
    }

    // dimension and world change together; inside one world only DimensionTypeComponent changes
    void moveToLevel(const Level &level);

    // null until the actor enters a world; a world change replaces the handle, the actor's external ids stay
    entt::handle getLevelEntity();
    entt::const_handle getLevelEntity() const;

    // the bus of the server whose level the actor was last moved into; null before that
    EventBus *getEventBus() const {
        return mEventBus;
    }

    bool isIn(const Level &level) const;

    bool sharesLevelWith(const Actor &other) const {
        return getDimension() == other.getDimension() && mWorldId == other.mWorldId;
    }

    int32_t getPortalCooldown() const {
        return _portalState().mCooldown;
    }

    void setPortalCooldown(int32_t ticks) {
        _portalState().mCooldown = ticks;
    }

    int64_t getLastPortalTick() const {
        return _portalState().mLastContactTick;
    }

    void setLastPortalTick(int64_t tick) {
        _portalState().mLastContactTick = tick;
    }

    int32_t getPortalTicks() const {
        return _portalState().mContactTicks;
    }

    void setPortalTicks(int32_t ticks) {
        auto &portal = _portalState();
        portal.mContactTicks = ticks;
        if (ticks == 0)
            portal.mSearch.reset();
    }

    // x pitch, y yaw, z head yaw: built from the components that hold them
    Vector3f getRotation() const {
        const Vector2f &rotation = mActorRotation->mRotationDegree;
        return Vector3f(rotation.x, rotation.y, mHeadRotation->mHeadRot);
    }

    void setRotation(const Vector3f &rotation) {
        mActorRotation->mRotationDegree = Vector2f(rotation.x, rotation.y);
        mHeadRotation->mHeadRot = rotation.z;
        // a mob's body turns with its yaw
        if (mBodyRotation != nullptr)
            mBodyRotation->mBodyRot = rotation.y;
    }

    // a mob's body yaw; the yaw of the other actors
    float getBodyRotation() const {
        return mBodyRotation != nullptr ? mBodyRotation->mBodyRot : mActorRotation->mRotationDegree.y;
    }

    const Vector3f &getMotion() const {
        return mStateVector->mPositionDelta;
    }

    void setMotion(const Vector3f &motion) {
        mStateVector->mPositionDelta = motion;
    }

    int64_t getVehicleId() const {
        return mActorState->mRide.mVehicleId;
    }

    bool isRiding() const {
        return getVehicleId() != 0;
    }

    const std::vector<int64_t> &getPassengers() const {
        return mActorState->mRide.mPassengers;
    }

    bool hasPassengers() const {
        return !getPassengers().empty();
    }

    void _setVehicleId(int64_t vehicleId);

    void _addPassenger(int64_t passengerId) {
        mActorState->mRide.mPassengers.push_back(passengerId);
    }

    void _removePassenger(int64_t passengerId) {
        auto &passengers = mActorState->mRide.mPassengers;
        passengers.erase(std::remove(passengers.begin(), passengers.end(), passengerId), passengers.end());
    }

    void _clearPassengers() {
        mActorState->mRide.mPassengers.clear();
    }

    ActorFlags &getFlags() {
        return mFlags;
    }

    const ActorFlags &getFlags() const {
        return mFlags;
    }

    float getNameplateRenderDistance() const {
        return mNameplateRenderDistance;
    }

    void setNameplateRenderDistance(float distance) {
        mNameplateRenderDistance = distance;
    }

    ActorAttributes &getAttributes() {
        return mAttributes;
    }

    const ActorAttributes &getAttributes() const {
        return mAttributes;
    }

    bool isOnFire() const {
        return mFlags.get(ActorFlag::OnFire);
    }

    void setOnFire(bool onFire = true);

    void setFireTicks(int fireTicks);

    void extinguish();

    int getFireTicks() const {
        return _combatState().mFireTicks;
    }

    bool tickFire();

    bool isOnGround() const {
        return mCollisionState->mOnGround;
    }

    void setOnGround(bool onGround) {
        mCollisionState->mOnGround = onGround;
    }

    bool hasHorizontalCollision() const {
        return mCollisionState->mHorizontalCollision;
    }

    void setHorizontalCollision(bool collision) {
        mCollisionState->mHorizontalCollision = collision;
    }

    void makeStuckInBlock(const Vector3f &multiplier) {
        mCollisionState->mStuckMultiplier = multiplier;
        mCollisionState->mStuck = true;
    }

    bool takeStuckMultiplier(Vector3f &multiplier) {
        if (!mCollisionState->mStuck)
            return false;

        multiplier = mCollisionState->mStuckMultiplier;
        mCollisionState->mStuck = false;
        return true;
    }

    float getFallDistance() const {
        return mCollisionState->mFallDistance;
    }

    float getHighestPosition() const {
        return mCollisionState->mHighestPosition;
    }

    void setHighestPosition(float highestPosition) {
        mCollisionState->mHighestPosition = highestPosition;
    }

    void updateFallDistance() {
        mCollisionState->mFallDistance = mCollisionState->mHighestPosition - getPosition().y;
    }

    void resetFallDistance() {
        mCollisionState->mFallDistance = 0.0f;
        mCollisionState->mHighestPosition = getPosition().y;
    }

    ExperienceManager &getExperience() {
        return mExperience;
    }

    const ExperienceManager &getExperience() const {
        return mExperience;
    }

    void syncExperience() {
        mExperience.applyTo(mAttributes);
    }

    void setXpAndProgress(int level, float progress);

    void addXp(int amount);

    void addXpLevels(int amount);

    float getHealth() const;

    void setHealth(float health);

    float getMaxHealth() const;

    void setMaxHealth(float maxHealth);

    bool isAlive() const;

    // the game freezes mobs only, players included
    virtual bool canFreeze() const {
        return false;
    }

    // instant effects included: a refused effect is neither added nor applied
    virtual bool canBeAffected(MobEffectId id) const {
        (void) id;
        return true;
    }

    void markInFreezingBlock(int64_t tick) {
        _combatState().mFreezingBlockTick = tick;
    }

    bool touchedFreezingBlock(int64_t tick) const {
        return _combatState().mFreezingBlockTick == tick;
    }

    int getNoDamageTicks() const {
        return _combatState().mNoDamageTicks;
    }

    void setNoDamageTicks(int ticks) {
        _combatState().mNoDamageTicks = std::max(0, ticks);
    }

    static constexpr int SPAWN_INVULNERABILITY_TICKS = 60;

    bool isSpawnInvulnerable() const {
        return _combatState().mSpawnInvulnerabilityTicks > 0;
    }

    void grantSpawnInvulnerability() {
        _combatState().mSpawnInvulnerabilityTicks = SPAWN_INVULNERABILITY_TICKS;
    }

    void tickSpawnInvulnerability() {
        auto &ticks = _combatState().mSpawnInvulnerabilityTicks;
        if (ticks > 0)
            --ticks;
    }

    float getLastDamageAmount() const {
        return _combatState().mLastDamageAmount;
    }

    void setLastDamageAmount(float amount) {
        _combatState().mLastDamageAmount = std::max(0.0f, amount);
    }

    int getAttackTime() const {
        return _combatState().mAttackTime;
    }

    void setAttackTime(int ticks) {
        _combatState().mAttackTime = std::max(0, ticks);
    }

    void tickCombat(int tickDiff = 1);

    // a sculk catalyst handles each death once
    bool isHandledBySculkCatalyst() const {
        return _combatState().mHandledBySculkCatalyst;
    }

    void setHandledBySculkCatalyst() {
        _combatState().mHandledBySculkCatalyst = true;
    }

    MovementGameEventState &getMovementGameEventState() {
        return mMovementGameEventState;
    }

    // the experience this death drops, taken: it is not dropped any more; 0 when there is none to take
    virtual int32_t takeDeathExperience(ServerNetworkHandler &owner) {
        (void) owner;
        return 0;
    }

    void knockBack(float x, float z, float force = 0.4f, float verticalLimit = 0.4f);

    // the push a plugin set for the hit being dealt: the next knockback this tick uses it in place of its own, the
    // others of that hit are skipped; tickCombat forgets it
    void setKnockbackOverride(float horizontal, float vertical) {
        auto &combat = _combatState();
        combat.mKnockbackOverride = true;
        combat.mKnockbackOverrideUsed = false;
        combat.mKnockbackHorizontal = horizontal;
        combat.mKnockbackVertical = vertical;
    }

    void clearKnockbackOverride() {
        _combatState().mKnockbackOverride = false;
        _combatState().mKnockbackOverrideUsed = false;
    }

    // the game's knockback with its own powers, as minecraft:apply_knockback_rules sets them; (x, z) points away
    // from the attacker
    void knockBack(float x, float z, float horizontalPower, float verticalPower, float verticalCap, float slowdownScale);

    float getFood() const;

    float getMaxFood() const;

    void setFood(float food);

    void addFood(float amount);

    bool isHungry() const;

    bool consumeStarveDamage() {
        const bool starving = mPendingStarveDamage;
        mPendingStarveDamage = false;
        return starving;
    }

    bool canSprint() const {
        return getFood() > 6.0f;
    }

    bool canEat() const;

    float getSaturation() const;

    void setSaturation(float saturation);

    void addSaturation(float amount);

    float getExhaustion() const;

    void setExhaustion(float exhaustion);

    void exhaust(float amount);

    int getFoodTickTimer() const {
        return mFoodTickTimer;
    }

    void setFoodTickTimer(int foodTickTimer);

    bool isHungerEnabled() const {
        return mHungerEnabled;
    }

    void setHungerEnabled(bool enabled) {
        mHungerEnabled = enabled;
    }

    void consumeFood(int nutrition, float saturation);

    void resetHunger();
    void resetHungerAndExperience();

    bool tickHunger(int tickDiff, int difficulty, bool naturalRegeneration);

    bool isDead() const {
        return _combatState().mIsDead;
    }

    void setDead(bool isDead) {
        _combatState().mIsDead = isDead;
    }

    void kill();

    // takes the amount as is: resistance belongs to the caller, see resistDamage
    float reduceHealth(float amount);

    float resistDamage(float amount) const;

    float heal(float amount, HealCause cause = HealCause::Heal);

    // the filter may rewrite the amount and returns false to cancel; the listener sees what was healed
    using HealFilter = std::function<bool(Actor &, float &, HealCause)>;
    using HealListener = std::function<void(Actor &, float, HealCause)>;

    static void setHealHooks(HealFilter filter, HealListener listener) {
        sHealFilter = std::move(filter);
        sHealListener = std::move(listener);
    }

    // every health write through setHealth, reduceHealth, heal and kill
    using HealthListener = std::function<void(Actor &, float, float)>;

    static void setHealthListener(HealthListener listener) {
        sHealthListener = std::move(listener);
    }

    MobEffectManager &getEffects() {
        return mEffects;
    }

    const MobEffectManager &getEffects() const {
        return mEffects;
    }

    bool addEffect(const MobEffectInstance &effect) {
        return mEffects.add(effect);
    }

    bool removeEffect(MobEffectId id) {
        return mEffects.remove(id);
    }

    bool hasEffect(MobEffectId id) const {
        return mEffects.has(id);
    }

    const MobEffectInstance *getEffect(MobEffectId id) const {
        return mEffects.get(id);
    }

    const std::vector<std::string> &getTags() const {
        return mActorState->mTags;
    }

    bool hasTag(const std::string &tag) const;

    bool addTag(const std::string &tag);

    bool removeTag(const std::string &tag);

    void saveTags(Tag &data) const;

    void loadTags(const Tag &data);

    int64_t getVisibleEffectsData() const;

    bool refreshVisibleEffects();

    bool isUndead() const;

    bool isArthropod() const;

    bool isFireImmune() const;

    float getMeleeEnchantmentBonus(const ItemStack &weapon) const;

    void onMeleeEnchantmentHit(const ItemStack &weapon);

    bool tickEffects(int32_t tickDiff = 1) {
        return mEffects.tick(tickDiff);
    }

    float getMovementSpeedMultiplier() const {
        return mEffects.movementSpeedMultiplier();
    }

    float computeFallDamage(float distance) const;

protected:
    // the actor's entity from its construction: in a world's registry, or in the one of the actors outside any
    // world; the registry stays mutable through a const actor
    entt::handle _entity() const;

    // a world change copies the components to the destination's candidate entity: a throw leaves the source intact
    virtual void _copyComponentsTo(entt::handle destination) const;

    // the candidate became the actor's entity: cached component pointers follow it
    virtual void _bindComponents() noexcept {}

    // ServerActor only: players and item actors have no limited lifetime
    void _emplaceLifetimeComponent();

    // MobActor only: the actors with a body
    void _emplaceBodyRotationComponent();

    ActorLifetimeComponent::State &_lifetimeState() {
        return mActorState->mLifetime;
    }

    const ActorLifetimeComponent::State &_lifetimeState() const {
        return mActorState->mLifetime;
    }

    const ActorSize *storedNominalSize() const {
        return mNominalDimensions != nullptr ? &mNominalDimensions->mSize : nullptr;
    }

    ActorSize nominalSizeOr(ActorSize fallback) const {
        const ActorSize *size = storedNominalSize();
        return size != nullptr ? *size : fallback;
    }

    void setNominalSize(ActorSize size) const;

    void _clearSculkCatalystDeathMarker() {
        _combatState().mHandledBySculkCatalyst = false;
    }

    MovementGameEventState mMovementGameEventState;
    void _changeFood(float food);

    static inline HealFilter sHealFilter;
    static inline HealListener sHealListener;
    static inline HealthListener sHealthListener;

    void _healthChanged(float previous) {
        if (sHealthListener && getHealth() != previous)
            sHealthListener(*this, previous, getHealth());
    }

    static const float EXHAUSTION_PER_UNIT;
    static const float FALL_DAMAGE_THRESHOLD;
    static const int FOOD_TICK_PERIOD = 80;

    // the constructor of each kind tags its entity
    template <typename Kind>
    void _addKind();

    uint32_t mWorldId = 0;
    EventBus *mEventBus = nullptr;
    int64_t mSentVisibleEffects = 0;
    // data 140, defined at 64 for every actor
    float mNameplateRenderDistance = 64.0f;
    ExperienceManager mExperience;
    int mFoodTickTimer = 0;
    // never reset: the peaceful food and health cadence
    int mHungerTicks = 0;
    bool mHungerEnabled = true;
    int mDifficulty = 2;
    bool mPendingStarveDamage = false;

private:
    friend class Level;
    friend class PortalBlock;
    friend class ActorMovementSystem;
    friend class PostMoveTravelVelocitySystem;

    StateVectorComponent &_movementState() {
        return *mStateVector;
    }

    ActorCombatComponent::State &_combatState() {
        return mActorState->mCombat;
    }

    const ActorCombatComponent::State &_combatState() const {
        return mActorState->mCombat;
    }

    ActorPortalComponent::State &_portalState() {
        return mActorState->mPortal;
    }

    const ActorPortalComponent::State &_portalState() const {
        return mActorState->mPortal;
    }

    bool _isInWorld() const;
    // a world change, or leaving every world: the components go to the other registry's new entity
    void _moveToRegistry(entt::registry &destination, DimensionType dimension);
    // the world's registry closes: the actor keeps its state in the registry of the actors outside any world
    void _leaveWorld();
    // the dimension changes inside the world's registry: the entity stays, its requests do not
    void _changeDimension(DimensionType dimension);

    struct StateBacking {
        explicit StateBacking(Actor &actor) : mEffects(actor) {}

        ActorMetadataComponent::State mMetadata;
        ActorCombatComponent::State mCombat;
        ActorLifetimeComponent::State mLifetime;
        ActorPortalComponent::State mPortal;
        ActorRideComponent::State mRide;
        std::vector<std::string> mTags;
        ActorAttributes mAttributes;
        MobEffectManager mEffects;
    };

    StateBacking *_emplaceBaseComponents(uint64_t runtimeId);

    entt::registry *mRegistry;
    entt::entity mEntity;
    // owned by the facade components, which alias it: references survive a world change
    StateBacking *const mActorState;
    StateVectorComponent *mStateVector;
    ActorRotationComponent *mActorRotation;
    ActorHeadRotationComponent *mHeadRotation;
    // absent on the actors without a body
    MobBodyRotationComponent *mBodyRotation = nullptr;
    ActorCollisionStateComponent *mCollisionState;
    DimensionTypeComponent *mDimensionType;
    RuntimeIDComponent *mRuntimeIdComponent;
    ActorUniqueIDComponent *mUniqueIdComponent;
    // absent until a size is stored or the actor enters a world
    mutable AABBDimensionsComponent *mNominalDimensions = nullptr;

protected:
    ActorFlags &mFlags = mActorState->mMetadata.mFlags;
    ActorAttributes &mAttributes = mActorState->mAttributes;
    MobEffectManager &mEffects = mActorState->mEffects;
};

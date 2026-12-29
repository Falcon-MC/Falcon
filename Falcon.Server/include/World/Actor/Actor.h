#pragma once

#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/AABBShapeComponent.h"
#include "World/Actor/Component/ActorDataFlagComponent.h"
#include "World/Actor/Component/ActorHeadRotationComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/ActorRotationComponent.h"
#include "World/Actor/Component/ActorUniqueIDComponent.h"
#include "World/Actor/Component/AttributesComponent.h"
#include "World/Actor/Component/DimensionTypeComponent.h"
#include "World/Actor/Component/FallDistanceComponent.h"
#include "World/Actor/Component/GameEventMovementTrackingComponent.h"
#include "World/Actor/Component/MobBodyRotationComponent.h"
#include "World/Actor/Component/MobEffectsComponent.h"
#include "World/Actor/Component/MobHurtTimeComponent.h"
#include "World/Actor/Component/PortalCooldownDurationComponent.h"
#include "World/Actor/Component/RuntimeIDComponent.h"
#include "World/Actor/Component/StateVectorComponent.h"
#include "World/Actor/Component/TagsComponent.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ExperienceManager.h"
#include "Core/Math/Vector3f.h"
#include "Core/NBT/Tag.h"
#include "World/Level/Dimension/Dimension.h"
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
struct NetherPortalSearch;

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

    // levels of the fire protection enchantment over the armor worn
    virtual int getArmorFireProtection() const {
        return 0;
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

    // a sound as a definition names it: a level sound event, or a sound of sound_definitions.json with its dots
    void playDefinitionSound(ServerNetworkHandler &owner, const std::string &sound);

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
        if (mSpatialIndexDirty != nullptr && (position.x != getPosition().x || position.z != getPosition().z))
            *mSpatialIndexDirty = true;
        mStateVector->mPosition = position;
    }

    void teleport(const Vector3f &position);

    // where the actor was at the end of the last tick
    const Vector3f &getPreviousPosition() const {
        return mStateVector->mPreviousPosition;
    }

    // from here on the actor has not moved: placed, or the end of a tick
    void keepPreviousPosition() {
        mStateVector->mPreviousPosition = mStateVector->mPosition;
    }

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
        return mPortalCooldown->mCooldown;
    }

    void setPortalCooldown(int32_t ticks) {
        mPortalCooldown->mCooldown = ticks;
    }

    void restartPortalCooldown() {
        // the tick it starts in counts
        mPortalCooldown->mCooldown = mPortalCooldown->mCooldownDuration - 1;
    }

    int32_t getPortalWaitTime() const {
        return mPortalCooldown->mWaitTime;
    }

    // a tick outside any portal: the cooldown runs and the time spent in one goes four times faster than it came
    void tickOutsidePortal();

    int64_t getLastPortalTick() const {
        return mLastPortalTick;
    }

    void setLastPortalTick(int64_t tick) {
        mLastPortalTick = tick;
    }

    int32_t getPortalTicks() const {
        return mPortalCooldown->mTimeInPortal;
    }

    void setPortalTicks(int32_t ticks) {
        mPortalCooldown->mTimeInPortal = ticks;
        if (ticks == 0)
            mPortalSearch.reset();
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

    // the yaw and the body stay
    void setLookRotation(float pitch, float headYaw) {
        mActorRotation->mRotationDegree.x = pitch;
        mHeadRotation->mHeadRot = headYaw;
    }

    // a mob's body yaw; the yaw of the other actors
    float getBodyRotation() const {
        return mBodyRotation != nullptr ? mBodyRotation->mBodyRot : mActorRotation->mRotationDegree.y;
    }

    // the yaw and the head stay
    void setBodyRotation(float yaw) {
        if (mBodyRotation != nullptr)
            mBodyRotation->mBodyRot = yaw;
    }

    const Vector3f &getMotion() const {
        return mStateVector->mPositionDelta;
    }

    void setMotion(const Vector3f &motion) {
        mStateVector->mPositionDelta = motion;
    }

    // 0 when not riding
    int64_t getVehicleId() const;

    bool isRiding() const {
        return getVehicleId() != 0;
    }

    // good until any actor's ride links change or this actor changes world: the storage moves on removal
    const std::vector<int64_t> &getPassengers() const;

    bool hasPassengers() const {
        return !getPassengers().empty();
    }

    void _setVehicleId(int64_t vehicleId);

    void _addPassenger(int64_t passengerId);

    void _removePassenger(int64_t passengerId);

    void _clearPassengers();

    ActorFlags &getFlags() {
        return mDataFlags->mFlags;
    }

    const ActorFlags &getFlags() const {
        return mDataFlags->mFlags;
    }

    float getNameplateRenderDistance() const {
        return mNameplateRenderDistance;
    }

    void setNameplateRenderDistance(float distance) {
        mNameplateRenderDistance = distance;
    }

    ActorAttributes &getAttributes() {
        return mAttributesComponent->mAttributes;
    }

    const ActorAttributes &getAttributes() const {
        return mAttributesComponent->mAttributes;
    }

    bool isOnFire() const {
        return getFlags().get(ActorFlag::OnFire);
    }

    void setOnFire(bool onFire = true);

    void setFireTicks(int fireTicks);

    // set alight: fire protection shortens it, a longer fire stays
    void burnFor(int seconds);

    void extinguish();

    int getFireTicks() const;

    bool tickFire();

    bool isOnGround() const;

    void setOnGround(bool onGround);

    bool hasHorizontalCollision() const;

    void setHorizontalCollision(bool collision);

    // the next landing is skipped: no damage, no event, nothing trampled
    bool isImmuneToFallDamage() const;

    void setImmuneToFallDamage(bool immune);

    // several blocks slow the next move by their lowest factor on each axis; the fall starts again
    void makeStuckInBlock(const Vector3f &multiplier);

    bool takeStuckMultiplier(Vector3f &multiplier);

    float getFallDistance() const {
        return mFallDistance->mFallDistance;
    }

    float getHighestPosition() const {
        return mHighestPosition;
    }

    void setHighestPosition(float highestPosition) {
        mHighestPosition = highestPosition;
    }

    void updateFallDistance() {
        mFallDistance->mFallDistance = mHighestPosition - getPosition().y;
    }

    void resetFallDistance() {
        mFallDistance->mFallDistance = 0.0f;
        mHighestPosition = getPosition().y;
    }

    ExperienceManager &getExperience() {
        return mExperience;
    }

    const ExperienceManager &getExperience() const {
        return mExperience;
    }

    void syncExperience() {
        mExperience.applyTo(getAttributes());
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
        mFreezingBlockTick = tick;
    }

    bool touchedFreezingBlock(int64_t tick) const {
        return mFreezingBlockTick == tick;
    }

    // left of the window after a hit: only a stronger one lands in it
    int getNoDamageTicks() const {
        return mHurtTimeComponent->mHurtTime;
    }

    void setNoDamageTicks(int ticks) {
        mHurtTimeComponent->mHurtTime = std::max(0, ticks);
    }

    // the window a hit opens, unless a listener of the damage event sets another
    static constexpr int HIT_IMMUNITY_TICKS = 10;

    static constexpr int SPAWN_INVULNERABILITY_TICKS = 60;

    bool isSpawnInvulnerable() const {
        return mSpawnInvulnerabilityTicks > 0;
    }

    void grantSpawnInvulnerability() {
        mSpawnInvulnerabilityTicks = SPAWN_INVULNERABILITY_TICKS;
    }

    void tickSpawnInvulnerability() {
        if (mSpawnInvulnerabilityTicks > 0)
            --mSpawnInvulnerabilityTicks;
    }

    float getLastDamageAmount() const {
        return mLastDamageAmount;
    }

    void setLastDamageAmount(float amount) {
        mLastDamageAmount = std::max(0.0f, amount);
    }

    void tickCombat(int tickDiff = 1);

    // a sculk catalyst handles each death once
    bool isHandledBySculkCatalyst() const;

    void setHandledBySculkCatalyst();

    // good until another actor's tracking goes away: an event posted from here can do that
    GameEventMovementTrackingComponent &getMovementTracking();

    // the experience this death drops, taken: it is not dropped any more; 0 when there is none to take
    virtual int32_t takeDeathExperience(ServerNetworkHandler &owner) {
        (void) owner;
        return 0;
    }

    void knockBack(float x, float z, float force = 0.4f, float verticalLimit = 0.4f);

    // the push a plugin set for the hit being dealt: the next knockback this tick uses it in place of its own, the
    // others of that hit are skipped; tickCombat forgets it
    void setKnockbackOverride(float horizontal, float vertical) {
        mKnockbackOverride = true;
        mKnockbackOverrideUsed = false;
        mKnockbackHorizontal = horizontal;
        mKnockbackVertical = vertical;
    }

    void clearKnockbackOverride() {
        mKnockbackOverride = false;
        mKnockbackOverrideUsed = false;
    }

    // the game's knockback with its own powers, as minecraft:apply_knockback_rules sets them; (x, z) points away
    // from the attacker; an actor out of health keeps moving
    void knockBack(float x, float z, float horizontalPower, float verticalPower, float verticalCap, float slowdownScale);

    // the hit that killed it pushed it: its body is not still
    bool isKnockedBackOnDeath() const;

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

    bool isDead() const;

    void setDead(bool isDead);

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
        return mTags->mTags;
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

    float getMeleeEnchantmentBonus(Level &level, const ItemStack &weapon) const;

    float getImpalingBonus(Level &level, int32_t enchantmentLevel) const;

    void onMeleeEnchantmentHit(const ItemStack &weapon, ServerNetworkHandler &owner, Actor &attacker);

    // an attack's damage under its attacker's Strength and Weakness: each level in turn
    float applyAttackEffects(float damage) const;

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

    // MobActor only: the actors with a body
    void _emplaceBodyRotationComponent();

    const ActorSize *storedNominalSize() const {
        return mShape != nullptr ? &mShape->mSize : nullptr;
    }

    ActorSize nominalSizeOr(ActorSize fallback) const {
        const ActorSize *size = storedNominalSize();
        return size != nullptr ? *size : fallback;
    }

    void setNominalSize(ActorSize size) const;

    void _setPortalTimers(int32_t cooldownDuration, int32_t waitTime) {
        mPortalCooldown->mCooldownDuration = cooldownDuration;
        mPortalCooldown->mWaitTime = waitTime;
    }

    void _clearSculkCatalystDeathMarker();

    void _changeFood(float food);

    void _tickExhaustion(int difficulty);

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
    // only indexed players, owned by the handler whose index tracks them
    bool *mSpatialIndexDirty = nullptr;
    int64_t mSentVisibleEffects = 0;
    // data 140, defined at 64 for every actor
    float mNameplateRenderDistance = 64.0f;
    ExperienceManager mExperience;
    int mFoodTickTimer = 0;
    // never reset: the peaceful food and health cadence
    int mHungerTicks = 0;
    bool mHungerEnabled = true;
    bool mPendingStarveDamage = false;

private:
    friend class Level;
    friend class PortalBlock;
    friend class ActorMovementSystem;
    friend class PostMoveTravelVelocitySystem;
    friend class MobEffectManager;

    MobEffectsComponent &_mobEffects() const {
        return *mMobEffects;
    }

    StateVectorComponent &_movementState() {
        return *mStateVector;
    }

    bool _isInWorld() const;
    // a world change, or leaving every world: the components go to the other registry's new entity
    void _moveToRegistry(entt::registry &destination, DimensionType dimension);
    // the world's registry closes: the actor keeps its state in the registry of the actors outside any world
    void _leaveWorld();
    // the dimension changes inside the world's registry: the entity stays, its requests do not
    void _changeDimension(DimensionType dimension);

    // returns the state vector, the first component the actor caches
    StateVectorComponent *_emplaceBaseComponents(uint64_t runtimeId);

    entt::registry *mRegistry;
    entt::entity mEntity;
    StateVectorComponent *mStateVector;
    ActorDataFlagComponent *mDataFlags;
    AttributesComponent *mAttributesComponent;
    MobEffectsComponent *mMobEffects;
    TagsComponent<IDType<LevelTagSetIDType>> *mTags;
    ActorRotationComponent *mActorRotation;
    ActorHeadRotationComponent *mHeadRotation;
    // absent on the actors without a body
    MobBodyRotationComponent *mBodyRotation = nullptr;
    FallDistanceComponent *mFallDistance;
    MobHurtTimeComponent *mHurtTimeComponent;
    PortalCooldownDurationComponent *mPortalCooldown;
    // the fall distance is measured down from it; the game keeps no such value
    float mHighestPosition = 0.0f;
    DimensionTypeComponent *mDimensionType;
    RuntimeIDComponent *mRuntimeIdComponent;
    ActorUniqueIDComponent *mUniqueIdComponent;
    // absent until a size is stored or the actor enters a world
    mutable AABBShapeComponent *mShape = nullptr;
    // a nether portal's destination being looked up
    std::shared_ptr<NetherPortalSearch> mPortalSearch;
    int64_t mLastPortalTick = -1;
    // no game component holds these
    int64_t mFreezingBlockTick = -1;
    int mSpawnInvulnerabilityTicks = 0;
    float mLastDamageAmount = 0.0f;
    bool mKnockbackOverride = false;
    bool mKnockbackOverrideUsed = false;
    float mKnockbackHorizontal = 0.0f;
    float mKnockbackVertical = 0.0f;

protected:
    // the effects it runs are in MobEffectsComponent; it keeps the event callback and Falcon's derived state
    MobEffectManager mEffects{*this};
};

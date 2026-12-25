#include "World/Actor/Actor.h"

#include "World/Actor/Component/ActorOwnerComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/ActorIsKnockedBackOnDeathFlagComponent.h"
#include "World/Actor/Component/ActorLimitedLifetimeComponent.h"
#include "World/Actor/Component/BlockMovementSlowdownMultiplierComponent.h"
#include "World/Actor/Component/CurrentlyImmuneToFallDamageComponent.h"
#include "World/Actor/Component/DeathTickingComponent.h"
#include "World/Actor/Component/ExhaustionComponent.h"
#include "World/Actor/Component/ForceSendMotionPacketComponent.h"
#include "World/Actor/Component/HasTeleportedFlagComponent.h"
#include "World/Actor/Component/HorizontalCollisionFlagComponent.h"
#include "World/Actor/Component/IsDeadFlagComponent.h"
#include "World/Actor/Component/LiquidFlagComponents.h"
#include "World/Actor/Component/OnFireComponent.h"
#include "World/Actor/Component/WasHandledBySculkCatalystFlagComponent.h"
#include "World/Actor/Component/OnGroundFlagComponent.h"
#include "World/Actor/Component/PassengerComponent.h"
#include "World/Actor/Component/VehicleComponent.h"
#include "World/Actor/Mob/Component/PostMoveMobAiRequestComponent.h"
#include "World/Actor/Movement/ActorMovementTickNeededComponent.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Component/PushActorsRequestComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Threading/LiveSet.h"
#include "Core/Event/EventBus.h"
#include "Server/PropertiesSettings.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {
    // the game lifts a knocked back actor by 1.2 times the vertical power
    const float VERTICAL_KNOCKBACK_FACTOR = 1.2f;
    const float DEFAULT_KNOCKBACK_SLOWDOWN = 0.5f;
    const float FIRE_PROTECTION_SHARE = 0.15f;
    const int32_t FIRE_ASPECT_SECONDS = 4;
    const char *const UNDEAD_ACTORS[] = {"minecraft:bogged",
                                         "minecraft:drowned",
                                         "minecraft:husk",
                                         "minecraft:parched",
                                         "minecraft:phantom",
                                         "minecraft:skeleton",
                                         "minecraft:stray",
                                         "minecraft:wither",
                                         "minecraft:wither_skeleton",
                                         "minecraft:zombie",
                                         "minecraft:zombie_horse",
                                         "minecraft:zombie_pigman",
                                         "minecraft:zombie_villager",
                                         "minecraft:zombie_villager_v2"};

    const char *const ARTHROPOD_ACTORS[] = {"minecraft:spider", "minecraft:cave_spider", "minecraft:silverfish",
                                            "minecraft:endermite"};

    const char *const FIRE_IMMUNE_ACTORS[] = {
            "minecraft:blaze",           "minecraft:ender_dragon", "minecraft:ghast",
            "minecraft:magma_cube",      "minecraft:strider",      "minecraft:wither",
            "minecraft:wither_skeleton", "minecraft:zoglin",       "minecraft:zombie_pigman"};

    template <size_t N>
    bool containsIdentifier(const char *const (&identifiers)[N], const char *identifier) {
        for (const char *candidate: identifiers) {
            if (std::strcmp(candidate, identifier) == 0)
                return true;
        }

        return false;
    }

    // a string once, not one built at every question about the health
    const std::string ATTRIBUTE_HEALTH = "minecraft:health";
    const char *ATTRIBUTE_HUNGER = "minecraft:player.hunger";
    const char *ATTRIBUTE_SATURATION = "minecraft:player.saturation";
    const char *ATTRIBUTE_EXHAUSTION = "minecraft:player.exhaustion";

    const int DIFFICULTY_PEACEFUL = 0;
    const int DIFFICULTY_EASY = 1;
    const int DIFFICULTY_NORMAL = 2;
    const int DIFFICULTY_HARD = 3;

    // never freed: an actor owned by a static can outlive any static set
    LiveSet<Actor> &liveActors() {
        static auto *actors = new LiveSet<Actor>();
        return *actors;
    }

    // the actors outside any world: created, loading, prototypes; never freed for the same reason
    entt::registry &unplacedActors() {
        static entt::registry *registry = Level::createActorRegistry().release();
        return *registry;
    }

    template <typename... Kinds>
    void copyKinds(const entt::registry &source, entt::entity from, entt::registry &destination, entt::entity to) {
        ((source.all_of<Kinds>(from) ? (void) destination.emplace<Kinds>(to) : (void) 0), ...);
    }

    template <typename Flag>
    void setFlagComponent(entt::registry &registry, entt::entity entity, bool value) {
        if (value)
            registry.emplace_or_replace<Flag>(entity);
        else
            registry.remove<Flag>(entity);
    }

    template <typename Component>
    void copyComponent(const entt::registry &source, entt::entity from, entt::registry &destination, entt::entity to) {
        if (const auto *component = source.try_get<Component>(from))
            destination.emplace<Component>(to, *component);
    }
}

const float Actor::EXHAUSTION_PER_UNIT = 4.0f;
const float Actor::FALL_DAMAGE_THRESHOLD = 3.0f;

Actor::Actor(uint64_t runtimeId)
        : mRegistry(&unplacedActors()), mEntity(mRegistry->create()), mStateVector(_emplaceBaseComponents(runtimeId)),
          mDataFlags(&mRegistry->get<ActorDataFlagComponent>(mEntity)),
          mAttributesComponent(&mRegistry->get<AttributesComponent>(mEntity)),
          mMobEffects(&mRegistry->get<MobEffectsComponent>(mEntity)),
          mTags(&mRegistry->get<TagsComponent<IDType<LevelTagSetIDType>>>(mEntity)),
          mActorRotation(&mRegistry->get<ActorRotationComponent>(mEntity)),
          mHeadRotation(&mRegistry->get<ActorHeadRotationComponent>(mEntity)),
          mFallDistance(&mRegistry->get<FallDistanceComponent>(mEntity)),
          mHurtTimeComponent(&mRegistry->get<MobHurtTimeComponent>(mEntity)),
          mPortalCooldown(&mRegistry->get<PortalCooldownDurationComponent>(mEntity)),
          mDimensionType(&mRegistry->get<DimensionTypeComponent>(mEntity)),
          mRuntimeIdComponent(&mRegistry->get<RuntimeIDComponent>(mEntity)),
          mUniqueIdComponent(&mRegistry->get<ActorUniqueIDComponent>(mEntity)) {
    liveActors().add(this);
}

Actor::~Actor() {
    liveActors().remove(this);
    mRegistry->destroy(mEntity);
}

bool Actor::exists(const Actor *actor) {
    return liveActors().contains(actor);
}

void Actor::setOnFire(bool onFire) {
    if (onFire)
        setFireTicks(std::max(getFireTicks(), 160));
    else
        extinguish();
}

void Actor::setFireTicks(int fireTicks) {
    const int ticks = std::max(0, std::min(fireTicks, 32767));
    if (ticks > 0)
        mRegistry->emplace_or_replace<OnFireComponent>(mEntity, ticks);
    else
        mRegistry->remove<OnFireComponent>(mEntity);
    getFlags().set(ActorFlag::OnFire, ticks > 0);
}

void Actor::burnFor(int seconds) {
    const float share = std::max(0.0f, 1.0f - FIRE_PROTECTION_SHARE * (float) getArmorFireProtection());
    const int ticks = (int) std::lround((float) (seconds * 20) * share);
    if (ticks > getFireTicks())
        setFireTicks(ticks);
}

void Actor::extinguish() {
    mRegistry->remove<OnFireComponent>(mEntity);
    getFlags().set(ActorFlag::OnFire, false);
}

int Actor::getFireTicks() const {
    const auto *fire = mRegistry->try_get<OnFireComponent>(mEntity);
    return fire != nullptr ? fire->mFireTicks : 0;
}

bool Actor::tickFire() {
    auto *fire = mRegistry->try_get<OnFireComponent>(mEntity);
    if (fire == nullptr || --fire->mFireTicks <= 0) {
        extinguish();
        return false;
    }

    getFlags().set(ActorFlag::OnFire, true);
    return fire->mFireTicks % 20 == 0;
}

bool Actor::isDead() const {
    return mRegistry->all_of<IsDeadFlagComponent>(mEntity);
}

void Actor::setDead(bool isDead) {
    setFlagComponent<IsDeadFlagComponent>(*mRegistry, mEntity, isDead);
    if (!isDead)
        mRegistry->remove<ActorIsKnockedBackOnDeathFlagComponent>(mEntity);
}

bool Actor::isHandledBySculkCatalyst() const {
    return mRegistry->all_of<WasHandledBySculkCatalystFlagComponent>(mEntity);
}

void Actor::setHandledBySculkCatalyst() {
    mRegistry->emplace_or_replace<WasHandledBySculkCatalystFlagComponent>(mEntity);
}

void Actor::_clearSculkCatalystDeathMarker() {
    mRegistry->remove<WasHandledBySculkCatalystFlagComponent>(mEntity);
}

GameEventMovementTrackingComponent &Actor::getMovementTracking() {
    return mRegistry->get_or_emplace<GameEventMovementTrackingComponent>(mEntity);
}

StateVectorComponent *Actor::_emplaceBaseComponents(uint64_t runtimeId) {
    entt::registry &registry = *mRegistry;
    registry.emplace<ActorOwnerComponent>(mEntity, this);
    registry.emplace<DimensionTypeComponent>(mEntity);
    registry.emplace<RuntimeIDComponent>(mEntity, runtimeId);
    // the runtime id until the server assigns one
    registry.emplace<ActorUniqueIDComponent>(mEntity, (int64_t) runtimeId);
    auto &stateVector = registry.emplace<StateVectorComponent>(mEntity);
    registry.emplace<ActorRotationComponent>(mEntity);
    registry.emplace<ActorHeadRotationComponent>(mEntity);
    registry.emplace<ActorDataFlagComponent>(mEntity);
    registry.emplace<AttributesComponent>(mEntity);
    registry.emplace<MobEffectsComponent>(mEntity);
    registry.emplace<TagsComponent<IDType<LevelTagSetIDType>>>(mEntity);
    registry.emplace<FallDistanceComponent>(mEntity);
    registry.emplace<MobHurtTimeComponent>(mEntity);
    registry.emplace<PortalCooldownDurationComponent>(mEntity);
    return &stateVector;
}

void Actor::_emplaceBodyRotationComponent() {
    mBodyRotation = &mRegistry->emplace<MobBodyRotationComponent>(mEntity, getRotation().y);
}

template <typename Kind>
bool Actor::hasKind() const {
    return mRegistry->all_of<Kind>(mEntity);
}

template <typename Kind>
void Actor::_addKind() {
    mRegistry->emplace_or_replace<Kind>(mEntity);
}

template bool Actor::hasKind<PlayerComponent>() const;
template bool Actor::hasKind<ItemActorFlagComponent>() const;
template bool Actor::hasKind<MobFlagComponent>() const;
template bool Actor::hasKind<PaintingFlagComponent>() const;
template bool Actor::hasKind<ExperienceOrbFlagComponent>() const;
template bool Actor::hasKind<ProjectileFlagComponent>() const;
template bool Actor::hasKind<ThrownTridentFlagComponent>() const;
template bool Actor::hasKind<FireworksRocketFlagComponent>() const;
template bool Actor::hasKind<MinecartFlagComponent>() const;
template bool Actor::hasKind<BoatFlagComponent>() const;
template bool Actor::hasKind<BreaksFallingBlocksFlagComponent>() const;
template void Actor::_addKind<PlayerComponent>();
template void Actor::_addKind<ItemActorFlagComponent>();
template void Actor::_addKind<MobFlagComponent>();
template void Actor::_addKind<PaintingFlagComponent>();
template void Actor::_addKind<ExperienceOrbFlagComponent>();
template void Actor::_addKind<ProjectileFlagComponent>();
template void Actor::_addKind<ThrownTridentFlagComponent>();
template void Actor::_addKind<FireworksRocketFlagComponent>();
template void Actor::_addKind<MinecartFlagComponent>();
template void Actor::_addKind<BoatFlagComponent>();
template void Actor::_addKind<BreaksFallingBlocksFlagComponent>();

entt::handle Actor::_entity() const {
    return entt::handle(*mRegistry, mEntity);
}

void Actor::setNominalSize(ActorSize size) const {
    if (mShape != nullptr)
        mShape->mSize = size;
    else
        mShape = &mRegistry->emplace<AABBShapeComponent>(mEntity, size);
}

bool Actor::_isInWorld() const {
    return mRegistry != &unplacedActors();
}

void Actor::_copyComponentsTo(entt::handle) const {}

void Actor::_moveToRegistry(entt::registry &destination, DimensionType dimension) {
    const auto *serverActor = dynamic_cast<const ServerActor *>(this);
    const ActorSize size = serverActor != nullptr
                                   ? serverActor->getSize()
                                   : nominalSizeOr({ServerActor::DEFAULT_WIDTH, ServerActor::DEFAULT_HEIGHT});
    const entt::registry &source = *mRegistry;
    const entt::entity entity = destination.create();
    try {
        destination.emplace<ActorOwnerComponent>(entity, this);
        destination.emplace<DimensionTypeComponent>(entity, dimension);
        destination.emplace<RuntimeIDComponent>(entity, *mRuntimeIdComponent);
        destination.emplace<ActorUniqueIDComponent>(entity, *mUniqueIdComponent);
        copyKinds<PlayerComponent, ItemActorFlagComponent, MobFlagComponent, PaintingFlagComponent,
                  ExperienceOrbFlagComponent, ProjectileFlagComponent, ThrownTridentFlagComponent,
                  FireworksRocketFlagComponent, MinecartFlagComponent, BoatFlagComponent,
                  BreaksFallingBlocksFlagComponent>(source, mEntity, destination, entity);
        copyComponent<ActorLimitedLifetimeComponent>(source, mEntity, destination, entity);
        copyComponent<DeathTickingComponent>(source, mEntity, destination, entity);
        copyComponent<PassengerComponent>(source, mEntity, destination, entity);
        copyComponent<VehicleComponent>(source, mEntity, destination, entity);
        destination.emplace<StateVectorComponent>(entity, *mStateVector);
        destination.emplace<ActorRotationComponent>(entity, *mActorRotation);
        destination.emplace<ActorHeadRotationComponent>(entity, *mHeadRotation);
        destination.emplace<ActorDataFlagComponent>(entity, *mDataFlags);
        destination.emplace<AttributesComponent>(entity, *mAttributesComponent);
        destination.emplace<MobEffectsComponent>(entity, *mMobEffects);
        destination.emplace<TagsComponent<IDType<LevelTagSetIDType>>>(entity, *mTags);
        if (mBodyRotation != nullptr)
            destination.emplace<MobBodyRotationComponent>(entity, *mBodyRotation);
        copyKinds<OnGroundFlagComponent, HorizontalCollisionFlagComponent, WasInWaterFlagComponent,
                  WasInLavaFlagComponent, ActorHeadWasInWaterFlagComponent>(source, mEntity, destination, entity);
        destination.emplace<FallDistanceComponent>(entity, *mFallDistance);
        destination.emplace<MobHurtTimeComponent>(entity, *mHurtTimeComponent);
        destination.emplace<PortalCooldownDurationComponent>(entity, *mPortalCooldown);
        copyKinds<IsDeadFlagComponent, WasHandledBySculkCatalystFlagComponent,
                  ActorIsKnockedBackOnDeathFlagComponent, CurrentlyImmuneToFallDamageComponent>(
                source, mEntity, destination, entity);
        copyComponent<OnFireComponent>(source, mEntity, destination, entity);
        copyComponent<BlockMovementSlowdownMultiplierComponent>(source, mEntity, destination, entity);
        copyComponent<GameEventMovementTrackingComponent>(source, mEntity, destination, entity);
        destination.emplace<AABBShapeComponent>(entity, size);
        _copyComponentsTo(entt::handle(destination, entity));
    } catch (...) {
        destination.destroy(entity);
        throw;
    }

    mRegistry->destroy(mEntity);
    mRegistry = &destination;
    mEntity = entity;
    mStateVector = &destination.get<StateVectorComponent>(entity);
    mDataFlags = &destination.get<ActorDataFlagComponent>(entity);
    mAttributesComponent = &destination.get<AttributesComponent>(entity);
    mMobEffects = &destination.get<MobEffectsComponent>(entity);
    mTags = &destination.get<TagsComponent<IDType<LevelTagSetIDType>>>(entity);
    mActorRotation = &destination.get<ActorRotationComponent>(entity);
    mHeadRotation = &destination.get<ActorHeadRotationComponent>(entity);
    if (mBodyRotation != nullptr)
        mBodyRotation = &destination.get<MobBodyRotationComponent>(entity);
    mFallDistance = &destination.get<FallDistanceComponent>(entity);
    mHurtTimeComponent = &destination.get<MobHurtTimeComponent>(entity);
    mPortalCooldown = &destination.get<PortalCooldownDurationComponent>(entity);
    mDimensionType = &destination.get<DimensionTypeComponent>(entity);
    mRuntimeIdComponent = &destination.get<RuntimeIDComponent>(entity);
    mUniqueIdComponent = &destination.get<ActorUniqueIDComponent>(entity);
    mShape = &destination.get<AABBShapeComponent>(entity);
    _bindComponents();
}

void Actor::_leaveWorld() {
    _moveToRegistry(unplacedActors(), getDimension());
    mEventBus = nullptr;
}

void Actor::setDimension(DimensionType dimension) {
    if (getDimension() == dimension)
        return;

    // leaving the level: the actor is in no level until moved into one
    if (_isInWorld())
        _moveToRegistry(unplacedActors(), dimension);
    else
        mRegistry->replace<DimensionTypeComponent>(mEntity, dimension);
}

void Actor::_changeDimension(DimensionType dimension) {
    const entt::handle entity = _entity();
    // requests queued in the old dimension go, as they do when the actor changes registry
    entity.remove<PostMoveMobAiRequestComponent, PushActorsRequestComponent, VehicleInputIntentComponent,
                  ActorMovementTickNeededComponent, HasTeleportedFlagComponent, ForceSendMotionPacketComponent>();
    entity.replace<DimensionTypeComponent>(dimension);
}

entt::handle Actor::getLevelEntity() {
    return _isInWorld() ? _entity() : entt::handle();
}

entt::const_handle Actor::getLevelEntity() const {
    return _isInWorld() ? entt::const_handle(*mRegistry, mEntity) : entt::const_handle();
}

int64_t Actor::getVehicleId() const {
    const auto *passenger = mRegistry->try_get<PassengerComponent>(mEntity);
    return passenger != nullptr ? passenger->mVehicleId : 0;
}

const std::vector<int64_t> &Actor::getPassengers() const {
    static const std::vector<int64_t> NONE;
    const auto *vehicle = mRegistry->try_get<VehicleComponent>(mEntity);
    return vehicle != nullptr ? vehicle->mPassengers : NONE;
}

void Actor::_setVehicleId(int64_t vehicleId) {
    if (getVehicleId() == vehicleId)
        return;

    if (const auto entity = getLevelEntity())
        entity.remove<PushActorsRequestComponent>();
    if (vehicleId != 0)
        mRegistry->emplace_or_replace<PassengerComponent>(mEntity, vehicleId);
    else
        mRegistry->remove<PassengerComponent>(mEntity);
}

void Actor::_addPassenger(int64_t passengerId) {
    mRegistry->get_or_emplace<VehicleComponent>(mEntity).mPassengers.push_back(passengerId);
}

void Actor::_removePassenger(int64_t passengerId) {
    auto *vehicle = mRegistry->try_get<VehicleComponent>(mEntity);
    if (vehicle == nullptr)
        return;

    auto &passengers = vehicle->mPassengers;
    passengers.erase(std::remove(passengers.begin(), passengers.end(), passengerId), passengers.end());
    if (passengers.empty())
        mRegistry->remove<VehicleComponent>(mEntity);
}

void Actor::_clearPassengers() {
    mRegistry->remove<VehicleComponent>(mEntity);
}

void Actor::moveToLevel(const Level &level) {
    entt::registry &destination = *level.mActorRegistry;
    if (mRegistry != &destination)
        _moveToRegistry(destination, level.getDimensionType());
    else if (getDimension() != level.getDimensionType())
        _changeDimension(level.getDimensionType());

    mWorldId = level.getWorldId();
    ServerNetworkHandler *owner = level.getOwner();
    mEventBus = owner != nullptr ? &owner->getEventBus() : nullptr;
}


bool Actor::isIn(const Level &level) const {
    return getDimension() == level.getDimensionType() && mWorldId == level.getWorldId();
}

bool Actor::isOnGround() const {
    return mRegistry->all_of<OnGroundFlagComponent>(mEntity);
}

void Actor::setOnGround(bool onGround) {
    setFlagComponent<OnGroundFlagComponent>(*mRegistry, mEntity, onGround);
}

bool Actor::hasHorizontalCollision() const {
    return mRegistry->all_of<HorizontalCollisionFlagComponent>(mEntity);
}

void Actor::setHorizontalCollision(bool collision) {
    setFlagComponent<HorizontalCollisionFlagComponent>(*mRegistry, mEntity, collision);
}

bool Actor::isImmuneToFallDamage() const {
    return mRegistry->all_of<CurrentlyImmuneToFallDamageComponent>(mEntity);
}

void Actor::setImmuneToFallDamage(bool immune) {
    setFlagComponent<CurrentlyImmuneToFallDamageComponent>(*mRegistry, mEntity, immune);
}

void Actor::makeStuckInBlock(const Vector3f &multiplier) {
    resetFallDistance();
    // a player's own movement looks the blocks up itself
    if (isPlayer())
        return;

    auto *slowdown = mRegistry->try_get<BlockMovementSlowdownMultiplierComponent>(mEntity);
    if (slowdown == nullptr) {
        mRegistry->emplace<BlockMovementSlowdownMultiplierComponent>(mEntity, multiplier);
        return;
    }
    const Vector3f &pending = slowdown->mMultiplier;
    slowdown->mMultiplier = Vector3f(std::min(pending.x, multiplier.x), std::min(pending.y, multiplier.y),
                                     std::min(pending.z, multiplier.z));
}

bool Actor::takeStuckMultiplier(Vector3f &multiplier) {
    const auto *slowdown = mRegistry->try_get<BlockMovementSlowdownMultiplierComponent>(mEntity);
    if (slowdown == nullptr)
        return false;

    multiplier = slowdown->mMultiplier;
    mRegistry->remove<BlockMovementSlowdownMultiplierComponent>(mEntity);
    return true;
}

void Actor::tickOutsidePortal() {
    if (getPortalTicks() > 0)
        setPortalTicks(std::max(0, getPortalTicks() - 4));
    if (getPortalCooldown() > 0)
        setPortalCooldown(getPortalCooldown() - 1);
}

void Actor::teleport(const Vector3f &position) {
    setPosition(position);
    keepPreviousPosition();
    setMotion(Vector3f(0.0f, 0.0f, 0.0f));
    resetFallDistance();
    if (dynamic_cast<ServerActor *>(this) == nullptr) {
        setOnGround(true);
        return;
    }

    mRegistry->emplace_or_replace<HasTeleportedFlagComponent>(mEntity);
    mRegistry->emplace_or_replace<ForceSendMotionPacketComponent>(mEntity);
}

void Actor::setXpAndProgress(int level, float progress) {
    mExperience.setXpAndProgress(level, progress);
    syncExperience();
}

void Actor::addXp(int amount) {
    if (isPlayer() && mEventBus != nullptr && mEventBus->before().mPlayerExperienceChange.hasSubscribers()) {
        PlayerExperienceChangeBeforeEvent event(static_cast<ServerPlayer &>(*this), amount);
        mEventBus->before().mPlayerExperienceChange.emit(event);
        if (event.isCancelled())
            return;
        amount = event.mXp;
    }

    mExperience.addXp(amount);
    syncExperience();
}

void Actor::addXpLevels(int amount) {
    mExperience.addXpLevels(amount);
    syncExperience();
}

float Actor::getHealth() const {
    return getAttributes().get(ATTRIBUTE_HEALTH);
}

void Actor::setHealth(float health) {
    const float previous = getHealth();
    getAttributes().setClamped(ATTRIBUTE_HEALTH, health);
    _healthChanged(previous);
}

float Actor::getMaxHealth() const {
    return getAttributes().getMaximum(ATTRIBUTE_HEALTH);
}

void Actor::setMaxHealth(float maxHealth) {
    getAttributes().setBaseMaximum(ATTRIBUTE_HEALTH, maxHealth);
}

void Actor::playDefinitionSound(ServerNetworkHandler &owner, const std::string &sound) {
    if (sound.empty())
        return;

    Level &level = owner.getLevelFor(*this);
    if (sound.find('.') != std::string::npos)
        owner.playNamedSound(level, sound, getPosition(), 1.0f, 1.0f);
    else
        owner.playLevelSound(level, sound, getPosition(), getIdentifier());
}

bool Actor::catchFireFrom(const Actor &attacker, Difficulty difficulty) {
    if (!attacker.isOnFire() || attacker.isPlayer() || hasEffect(MobEffectId::FireResistance))
        return false;

    const int fireTicks = 2 * (int) difficulty * 20;
    if (fireTicks <= getFireTicks())
        return false;

    setFireTicks(fireTicks);
    return true;
}

std::string Actor::getName() const {
    const std::string identifier = getIdentifier();
    const size_t separator = identifier.find(':');
    return "%entity." + (separator == std::string::npos ? identifier : identifier.substr(separator + 1)) + ".name";
}

bool Actor::isAlive() const {
    return getHealth() > 0.0f;
}

void Actor::tickCombat(int tickDiff) {
    if (tickDiff <= 0)
        return;

    clearKnockbackOverride();
    mHurtTimeComponent->mHurtTime = std::max(0, mHurtTimeComponent->mHurtTime - tickDiff);
    if (mHurtTimeComponent->mHurtTime == 0)
        mLastDamageAmount = 0.0f;
}

void Actor::knockBack(float x, float z, float force, float verticalLimit) {
    knockBack(x, z, force, force, verticalLimit, DEFAULT_KNOCKBACK_SLOWDOWN);
}

bool Actor::isKnockedBackOnDeath() const {
    return mRegistry->all_of<ActorIsKnockedBackOnDeathFlagComponent>(mEntity);
}

void Actor::knockBack(float x, float z, float horizontalPower, float verticalPower, float verticalCap,
                      float slowdownScale) {
    if (mKnockbackOverride) {
        if (mKnockbackOverrideUsed)
            return;
        mKnockbackOverrideUsed = true;
        horizontalPower = mKnockbackHorizontal;
        verticalPower = mKnockbackHorizontal;
        verticalCap = mKnockbackVertical;
    }
    // a negative resistance pushes harder; the game weakens both powers alike
    const float resistance = getAttributes().get("minecraft:knockback_resistance") + getArmorKnockbackResistance();
    const float kept = std::max(1.0f - resistance, 0.0f);
    if (kept <= 0.0f)
        return;
    const float horizontal = horizontalPower * kept;
    const float vertical = verticalPower * kept;
    const float slowdown = std::min(std::max(slowdownScale, 0.0f), 1.0f);

    const float length = std::sqrt(x * x + z * z);
    const float directionX = length < 0.0001f ? 0.0f : x / length;
    const float directionZ = length < 0.0001f ? 0.0f : z / length;

    Vector3f motion = getMotion();
    motion.x = motion.x * slowdown + directionX * horizontal;
    motion.y = std::min(vertical * VERTICAL_KNOCKBACK_FACTOR + motion.y * slowdown, verticalCap);
    motion.z = motion.z * slowdown + directionZ * horizontal;
    setMotion(motion);
    if (!isAlive())
        mRegistry->emplace_or_replace<ActorIsKnockedBackOnDeathFlagComponent>(mEntity);
    if (isPlayer())
        static_cast<ServerPlayer *>(this)->scheduleKnockback(motion);
}

float Actor::getFood() const {
    return getAttributes().get(ATTRIBUTE_HUNGER);
}

float Actor::getMaxFood() const {
    return getAttributes().getMaximum(ATTRIBUTE_HUNGER);
}

void Actor::setFood(float food) {
    getAttributes().setClamped(ATTRIBUTE_HUNGER, food);
}

void Actor::addFood(float amount) {
    setFood(getAttributes().get(ATTRIBUTE_HUNGER) + amount);
}

bool Actor::isHungry() const {
    return getFood() < getMaxFood();
}

bool Actor::canEat() const {
    return isHungry();
}

float Actor::getSaturation() const {
    return getAttributes().get(ATTRIBUTE_SATURATION);
}

void Actor::setSaturation(float saturation) {
    getAttributes().setClamped(ATTRIBUTE_SATURATION, saturation);
}

void Actor::addSaturation(float amount) {
    setSaturation(getAttributes().get(ATTRIBUTE_SATURATION) + amount);
}

float Actor::getExhaustion() const {
    return getAttributes().get(ATTRIBUTE_EXHAUSTION);
}

void Actor::setExhaustion(float exhaustion) {
    getAttributes().setClamped(ATTRIBUTE_EXHAUSTION, exhaustion);
}

bool Actor::hasTag(const std::string &tag) const {
    const auto &tags = getTags();
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

bool Actor::addTag(const std::string &tag) {
    if (tag.empty() || hasTag(tag))
        return false;

    mTags->mTags.push_back(tag);
    return true;
}

bool Actor::removeTag(const std::string &tag) {
    auto &tags = mTags->mTags;
    const auto found = std::find(tags.begin(), tags.end(), tag);
    if (found == tags.end())
        return false;

    tags.erase(found);
    return true;
}

void Actor::saveTags(Tag &data) const {
    Tag tags = Tag::ofList(Tag::Type::String);
    for (const std::string &tag: getTags())
        tags.addToList(Tag::ofString(tag));
    data.put("Tags", tags);
}

void Actor::loadTags(const Tag &data) {
    mTags->mTags.clear();

    const Tag *tags = data.get("Tags");
    if (tags == nullptr || tags->getType() != Tag::Type::List)
        return;

    for (const Tag &tag: tags->getList()) {
        if (tag.getType() == Tag::Type::String)
            addTag(tag.asString());
    }
}

int64_t Actor::getVisibleEffectsData() const {
    if (mEffects.getAll().empty())
        return 0;

    std::map<int32_t, bool> visible;
    for (const auto &entry: mEffects.getAll()) {
        const MobEffectInstance &effect = entry.second;
        if (effect.mParticles)
            visible[(int32_t) effect.mId] = effect.mAmbient;
    }

    int64_t packed = 0;
    int packedCount = 0;
    for (const auto &entry: visible) {
        packed = (packed << 7) | ((int64_t) (entry.first & 0x3f) << 1) | (entry.second ? 1 : 0);
        if (++packedCount >= 8)
            break;
    }

    return packed;
}

bool Actor::refreshVisibleEffects() {
    const int64_t packed = getVisibleEffectsData();
    if (packed == mSentVisibleEffects)
        return false;

    mSentVisibleEffects = packed;
    return true;
}

bool Actor::isUndead() const {
    return containsIdentifier(UNDEAD_ACTORS, getIdentifier());
}

bool Actor::isArthropod() const {
    return containsIdentifier(ARTHROPOD_ACTORS, getIdentifier());
}

bool Actor::isFireImmune() const {
    return containsIdentifier(FIRE_IMMUNE_ACTORS, getIdentifier());
}

float Actor::getMeleeEnchantmentBonus(const ItemStack &weapon) const {
    float bonus = 1.25f * (float) ItemEnchantments::getLevel(weapon, EnchantmentIds::SHARPNESS);

    if (isUndead())
        bonus += 2.5f * (float) ItemEnchantments::getLevel(weapon, EnchantmentIds::SMITE);

    if (isArthropod())
        bonus += 2.5f * (float) ItemEnchantments::getLevel(weapon, EnchantmentIds::BANE_OF_ARTHROPODS);

    return bonus;
}

float Actor::applyAttackEffects(float damage) const {
    if (const MobEffectInstance *strength = getEffect(MobEffectId::Strength)) {
        for (int32_t level = 0; level < strength->level(); ++level)
            damage = damage * 1.3f + 1.0f;
    }
    if (const MobEffectInstance *weakness = getEffect(MobEffectId::Weakness)) {
        for (int32_t level = 0; level < weakness->level() && damage > 0.0f; ++level)
            damage = damage * 0.8f - 0.5f;
    }
    return std::max(0.0f, damage);
}

void Actor::onMeleeEnchantmentHit(const ItemStack &weapon) {
    const int32_t fireAspect = ItemEnchantments::getLevel(weapon, EnchantmentIds::FIRE_ASPECT);
    if (fireAspect > 0)
        burnFor(fireAspect * FIRE_ASPECT_SECONDS);

    const int32_t baneOfArthropods = ItemEnchantments::getLevel(weapon, EnchantmentIds::BANE_OF_ARTHROPODS);
    if (baneOfArthropods <= 0 || !isArthropod())
        return;

    MobEffectInstance slowness;
    slowness.mId = MobEffectId::Slowness;
    slowness.mDuration = 20 + std::rand() % (10 * baneOfArthropods);
    slowness.mAmplifier = 3;
    addEffect(slowness);
}

void Actor::exhaust(float amount) {
    if (!mHungerEnabled)
        return;

    if (isPlayer() && mEventBus != nullptr && mEventBus->before().mPlayerExhaust.hasSubscribers()) {
        PlayerExhaustBeforeEvent event(static_cast<ServerPlayer &>(*this), amount);
        mEventBus->before().mPlayerExhaust.emit(event);
        if (event.isCancelled())
            return;
        amount = event.mAmount;
    }

    setExhaustion(getExhaustion() + amount);
}

void Actor::_tickExhaustion(int difficulty) {
    const float exhaustion = getExhaustion();
    if (exhaustion < EXHAUSTION_PER_UNIT)
        return;

    // one unit a tick however much is owed; peaceful only spends the saturation
    setExhaustion(exhaustion - EXHAUSTION_PER_UNIT);
    const float saturation = getSaturation();
    if (saturation > 0.0f)
        setSaturation(saturation - 1.0f);
    else if (difficulty != DIFFICULTY_PEACEFUL && getFood() > 0.0f)
        _changeFood(std::max(0.0f, getFood() - 1.0f));
}

void Actor::_changeFood(float food) {
    if (isPlayer() && mEventBus != nullptr && mEventBus->before().mPlayerFoodChange.hasSubscribers()) {
        PlayerFoodChangeBeforeEvent event(static_cast<ServerPlayer &>(*this), food, getFood());
        mEventBus->before().mPlayerFoodChange.emit(event);
        if (event.isCancelled())
            return;
        food = event.mFood;
    }

    setFood(food);
}

void Actor::setFoodTickTimer(int foodTickTimer) {
    mFoodTickTimer = std::max(0, foodTickTimer);
}

void Actor::consumeFood(int nutrition, float saturation) {
    _changeFood(getFood() + (float) nutrition);
    addSaturation(saturation);
}

void Actor::resetHunger() {
    getAttributes().resetToDefault(ATTRIBUTE_HUNGER);
    getAttributes().resetToDefault(ATTRIBUTE_SATURATION);
    getAttributes().resetToDefault(ATTRIBUTE_EXHAUSTION);
    mFoodTickTimer = 0;
    mPendingStarveDamage = false;
}

void Actor::resetHungerAndExperience() {
    resetHunger();
    mExperience.reset();
    syncExperience();
}

bool Actor::tickHunger(int tickDiff, int difficulty, bool naturalRegeneration) {
    if (!isAlive() || !mHungerEnabled)
        return false;

    const float previousFood = getFood();
    const float previousSaturation = getSaturation();
    const float previousExhaustion = getExhaustion();
    const float previousHealth = getHealth();

    _tickExhaustion(difficulty);

    float food = getFood();
    const float maxHealth = getMaxHealth();

    mHungerTicks += tickDiff;
    if (difficulty == DIFFICULTY_PEACEFUL && mHungerTicks % 10 == 0) {
        if (food < getMaxFood()) {
            addFood(1.0f);
            food = getFood();
        }

        if (mHungerTicks % 20 == 0 && naturalRegeneration && getHealth() < maxHealth)
            heal(1.0f, HealCause::SelfHeal);
    }

    // the game compares whole hearts: 19.5 of 20 no longer heals
    const float health = std::ceil(getHealth());
    const bool regenerating = food >= 18.0f && naturalRegeneration && health > 0.0f && health < std::ceil(maxHealth);
    // the timer only runs while healing or starving: 80 ticks from the moment either starts
    if (!regenerating && food > 0.0f) {
        mFoodTickTimer = 0;
    } else if ((mFoodTickTimer += tickDiff) >= FOOD_TICK_PERIOD) {
        mFoodTickTimer = 0;
        if (regenerating) {
            heal(1.0f, HealCause::SelfHeal);
            if (const auto *costs = mRegistry->try_get<ExhaustionComponent>(mEntity))
                exhaust(costs->mHeal);
        } else if ((difficulty == DIFFICULTY_EASY && health > 10.0f) || (difficulty == DIFFICULTY_NORMAL && health > 1.0f)
                   || difficulty == DIFFICULTY_HARD) {
            mPendingStarveDamage = true;
        }
    }

    if (!canSprint())
        getFlags().set(ActorFlag::Sprinting, false);

    return getFood() != previousFood || getSaturation() != previousSaturation || getExhaustion() != previousExhaustion
           || getHealth() != previousHealth;
}

void Actor::kill() {
    setDead(true);
    mEffects.clear();
    // a respawn starts thawed
    mEffects.resetFreezing();
    extinguish();
    const float previous = getHealth();
    getAttributes().set(ATTRIBUTE_HEALTH, 0.0f);
    _healthChanged(previous);
    setMotion(Vector3f(0.0f, 0.0f, 0.0f));
    resetFallDistance();
    mHurtTimeComponent->mHurtTime = 0;
    mLastDamageAmount = 0.0f;
}

float Actor::reduceHealth(float amount) {
    if (amount <= 0.0f || !isAlive())
        return getHealth();

    const float absorption = getAttributes().get("minecraft:absorption");
    if (absorption > 0.0f) {
        const float absorbed = std::min(absorption, amount);
        getAttributes().setClamped("minecraft:absorption", absorption - absorbed);
        amount -= absorbed;
        // the effect ends with its last heart
        if (absorbed >= absorption)
            removeEffect(MobEffectId::Absorption);
    }

    const float previous = getHealth();
    getAttributes().setClamped(ATTRIBUTE_HEALTH, previous - amount);
    _healthChanged(previous);
    return getHealth();
}

float Actor::resistDamage(float amount) const {
    if (const MobEffectInstance *resistance = getEffect(MobEffectId::Resistance))
        amount *= std::max(0.0f, 1.0f - 0.2f * (float) resistance->level());
    return amount;
}

float Actor::heal(float amount, HealCause cause) {
    if (amount <= 0.0f || !isAlive())
        return getHealth();
    if (sHealFilter && (!sHealFilter(*this, amount, cause) || amount <= 0.0f))
        return getHealth();
    if (mEventBus != nullptr && mEventBus->before().mActorHeal.hasSubscribers()) {
        ActorHealBeforeEvent event(*this, amount, cause);
        mEventBus->before().mActorHeal.emit(event);
        amount = event.mHeal;
        if (event.isCancelled() || !(amount > 0.0f))
            return getHealth();
    }
    const float previous = getHealth();
    getAttributes().setClamped(ATTRIBUTE_HEALTH, previous + amount);
    _healthChanged(previous);
    if (sHealListener && getHealth() > previous)
        sHealListener(*this, getHealth() - previous, cause);
    return getHealth();
}

float Actor::computeFallDamage(float distance) const {
    if (hasEffect(MobEffectId::SlowFalling))
        return 0.0f;

    const MobEffectInstance *jumpBoost = getEffect(MobEffectId::JumpBoost);
    const float jumpBoostLevel = jumpBoost == nullptr ? 0.0f : (float) jumpBoost->level();
    const float damage = std::ceil(distance - FALL_DAMAGE_THRESHOLD - jumpBoostLevel);
    if (damage < 1.0f)
        return 0.0f;

    return damage;
}

#include "World/Actor/Actor.h"

#include "World/Actor/Component/ActorOwnerComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/ActorIsKnockedBackOnDeathFlagComponent.h"
#include "World/Actor/Component/ActorLimitedLifetimeComponent.h"
#include "World/Actor/Component/BlockMovementSlowdownMultiplierComponent.h"
#include "World/Actor/Component/CurrentlyImmuneToFallDamageComponent.h"
#include "World/Actor/Component/DeathTickingComponent.h"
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
#include "World/Actor/ServerActor.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Threading/LiveSet.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>

namespace {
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

    template <typename Component>
    void copyComponent(const entt::registry &source, entt::entity from, entt::registry &destination, entt::entity to) {
        if (const auto *component = source.try_get<Component>(from))
            destination.emplace<Component>(to, *component);
    }
}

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

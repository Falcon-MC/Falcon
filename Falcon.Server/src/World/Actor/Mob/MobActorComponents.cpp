#include "World/Actor/Mob/MobActor.h"

#include "World/Actor/Component/ActorDataJumpDurationComponent.h"
#include "World/Actor/Component/AdmireItemComponent.h"
#include "World/Actor/Component/AmbientSoundServerComponent.h"
#include "World/Actor/Component/AngerLevelComponent.h"
#include "World/Actor/Component/AngryComponent.h"
#include "World/Actor/Component/AreaAttackComponent.h"
#include "World/Actor/Component/BoostableComponent.h"
#include "World/Actor/Component/BreakDoorAnnotationComponent.h"
#include "World/Actor/Component/BribeableComponent.h"
#include "World/Actor/Component/CanSeeInvisibleFlagComponent.h"
#include "World/Actor/Component/CelebrateHuntComponent.h"
#include "World/Actor/Component/DashCooldownTimerComponent.h"
#include "World/Actor/Component/DryingOutTimerComponent.h"
#include "World/Actor/Component/DwellerComponent.h"
#include "World/Actor/Component/ExplodeComponent.h"
#include "World/Actor/Component/GeneticsComponent.h"
#include "World/Actor/Component/GiveableComponent.h"
#include "World/Actor/Component/HeartbeatServerComponent.h"
#include "World/Actor/Component/InsideBlockNotifierComponent.h"
#include "World/Actor/Component/IsChasingDuringPlayFlagComponent.h"
#include "World/Actor/Component/IsPanickingFlagComponent.h"
#include "World/Actor/Component/OnEquipmentChangedComponent.h"
#include "World/Actor/Component/OpenDoorAnnotationComponent.h"
#include "World/Actor/Component/SuspectTrackingComponent.h"
#include "World/Actor/Component/TargetNearbyComponent.h"
#include "World/Actor/Component/TransformationComponent.h"
#include "World/Actor/Component/TrustComponent.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Component/HorseStandCounterComponent.h"
#include "World/Actor/Component/JumpTicksComponent.h"
#include "World/Actor/Component/MobIsJumpingFlagComponent.h"
#include "World/Actor/Component/SpawnActorComponent.h"
#include "World/Actor/Component/StrengthComponent.h"
#include "World/Actor/Component/MobEffectComponent.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

MobActor::MobActor(uint64_t runtimeId, const std::string &identifier)
        : ServerActor(runtimeId, identifier),
          mBoxData(&_entity().emplace<ActorDataBoundingBoxComponent>()),
          mOffsets(&_entity().emplace<OffsetsComponent>()),
          mDefinitionState(
                  _entity().emplace<MobDefinitionComponent>(std::make_shared<MobDefinitionState>()).mState.get()),
          mNavigation(&_entity().emplace<NavigationComponent>()),
          mMoveControl(&_entity().emplace<MoveControlComponent>()),
          mLookControl(&_entity().emplace<LookControlComponent>()),
          mJumpControl(&_entity().emplace<JumpControlComponent>()),
          mBodyControl(&_entity().emplace<BodyControlComponent>()),
          mLocalMoveVelocity(&_entity().emplace<LocalMoveVelocityComponent>()),
          mTravelSpeed(&_entity().emplace<MovementSpeedComponent>()),
          mJump(&_entity().emplace<MobJumpComponent>()),
          mEquipment(&_entity().emplace<ActorEquipmentComponent>()) {
    const entt::handle entity = _entity();
    mBreedableComponent = &entity.emplace<BreedableComponent>();
    mAgeableComponent = &entity.emplace<AgeableComponent>();
    mInteract = &entity.emplace<InteractComponent>();
    mSitComponent = &entity.emplace<SitComponent>();
    mMountTamingComponent = &entity.emplace<MountTamingComponent>();
    mBreathing = &entity.emplace<BreathableComponent>();
    mNoActionTime = &entity.emplace<NoActionTimeComponent>();
    _emplaceBodyRotationComponent();
    _addKind<MobFlagComponent>();
}

void MobActor::_copyComponentsTo(entt::handle destination) const {
    ServerActor::_copyComponentsTo(destination);
    const auto source = _entity();
    destination.emplace<ActorDataBoundingBoxComponent>(*mBoxData);
    destination.emplace<OffsetsComponent>(_offsetsIn(getSize()));
    destination.emplace<BreedableComponent>(*mBreedableComponent);
    destination.emplace<AgeableComponent>(*mAgeableComponent);
    destination.emplace<InteractComponent>(*mInteract);
    if (mGrowsCrop != nullptr)
        destination.emplace<GrowsCropComponent>(*mGrowsCrop);
    if (const auto *bribe = source.try_get<BribeableComponent>())
        destination.emplace<BribeableComponent>(*bribe);
    if (const auto *angry = source.try_get<AngryComponent>())
        destination.emplace<AngryComponent>(*angry);
    if (const auto *ambient = source.try_get<AmbientSoundServerComponent>())
        destination.emplace<AmbientSoundServerComponent>(*ambient);
    if (const auto *heartbeat = source.try_get<HeartbeatServerComponent>())
        destination.emplace<HeartbeatServerComponent>(*heartbeat);
    if (const auto *home = source.try_get<HomeComponent>())
        destination.emplace<HomeComponent>(*home);
    if (const auto *anger = source.try_get<AngerLevelComponent>())
        destination.emplace<AngerLevelComponent>(*anger);
    if (const auto *explode = source.try_get<ExplodeComponent>())
        destination.emplace<ExplodeComponent>(*explode);
    if (const auto *areaAttack = source.try_get<AreaAttackComponent>())
        destination.emplace<AreaAttackComponent>(*areaAttack);
    if (const auto *admiration = source.try_get<AdmireItemComponent>())
        destination.emplace<AdmireItemComponent>(*admiration);
    if (const auto *dweller = source.try_get<DwellerComponent>())
        destination.emplace<DwellerComponent>(*dweller);
    if (const auto *celebration = source.try_get<CelebrateHuntComponent>())
        destination.emplace<CelebrateHuntComponent>(*celebration);
    if (const auto *suspect = source.try_get<SuspectTrackingComponent>())
        destination.emplace<SuspectTrackingComponent>(*suspect);
    if (isPanicking())
        destination.emplace<IsPanickingFlagComponent>();
    if (canSeeInvisible())
        destination.emplace<CanSeeInvisibleFlagComponent>();
    if (isChasingDuringPlay())
        destination.emplace<IsChasingDuringPlayFlagComponent>();
    if (const auto *drying = source.try_get<DryingOutTimerComponent>())
        destination.emplace<DryingOutTimerComponent>(*drying);
    if (const auto *notifier = source.try_get<InsideBlockNotifierComponent>())
        destination.emplace<InsideBlockNotifierComponent>(*notifier);
    if (const auto *transformation = source.try_get<TransformationComponent>())
        destination.emplace<TransformationComponent>(*transformation);
    if (const auto *opened = source.try_get<OpenDoorAnnotationComponent>())
        destination.emplace<OpenDoorAnnotationComponent>(*opened);
    if (const auto *breaking = source.try_get<BreakDoorAnnotationComponent>())
        destination.emplace<BreakDoorAnnotationComponent>(*breaking);
    if (const auto *giveable = source.try_get<GiveableComponent>())
        destination.emplace<GiveableComponent>(*giveable);
    if (const auto *trust = source.try_get<TrustComponent>())
        destination.emplace<TrustComponent>(*trust);
    if (const auto *genetics = source.try_get<GeneticsComponent>())
        destination.emplace<GeneticsComponent>(*genetics);
    destination.emplace<SitComponent>(*mSitComponent);
    destination.emplace<MountTamingComponent>(*mMountTamingComponent);
    destination.emplace<BreathableComponent>(*mBreathing);
    destination.emplace<NoActionTimeComponent>(*mNoActionTime);
    destination.emplace<MobDefinitionComponent>(source.get<MobDefinitionComponent>());
    if (const auto *selector = source.try_get<GoalSelectorComponent>())
        destination.emplace<GoalSelectorComponent>(*selector);
    destination.emplace<NavigationComponent>(*mNavigation);
    destination.emplace<MoveControlComponent>(*mMoveControl);
    destination.emplace<LookControlComponent>(*mLookControl);
    destination.emplace<JumpControlComponent>(*mJumpControl);
    destination.emplace<BodyControlComponent>(*mBodyControl);
    destination.emplace<LocalMoveVelocityComponent>(*mLocalMoveVelocity);
    destination.emplace<MovementSpeedComponent>(*mTravelSpeed);
    destination.emplace<MobJumpComponent>(*mJump);
    if (isJumping())
        destination.emplace<MobIsJumpingFlagComponent>();
    if (const auto *cooldown = source.try_get<DashCooldownTimerComponent>())
        destination.emplace<DashCooldownTimerComponent>(*cooldown);
    if (const auto *stand = source.try_get<HorseStandCounterComponent>())
        destination.emplace<HorseStandCounterComponent>(*stand);
    if (const auto *strength = source.try_get<StrengthComponent>())
        destination.emplace<StrengthComponent>(*strength);
    if (const auto *boost = source.try_get<BoostableComponent>())
        destination.emplace<BoostableComponent>(*boost);
    if (const auto *hop = source.try_get<JumpTicksComponent>()) {
        destination.emplace<JumpTicksComponent>(*hop);
        destination.emplace<ActorDataJumpDurationComponent>(source.get<ActorDataJumpDurationComponent>());
    }
    if (const auto *sensor = source.try_get<EntitySensorComponent>())
        destination.emplace<EntitySensorComponent>(*sensor);
    if (const auto *nearby = source.try_get<TargetNearbyComponent>())
        destination.emplace<TargetNearbyComponent>(*nearby);
    if (const auto *lookedAt = source.try_get<LookedAtComponent>())
        destination.emplace<LookedAtComponent>(*lookedAt);
    const auto *state = source.try_get<DamageOverTimeComponent>();
    if (state != nullptr && state->mSource != nullptr)
        destination.emplace<DamageOverTimeComponent>(*state);
    const auto *timer = source.try_get<TimerComponent>();
    if (timer != nullptr && (timer->mSource != nullptr || timer->mLoaded))
        destination.emplace<TimerComponent>(*timer);
    const auto *scheduler = source.try_get<SchedulerComponent>();
    if (scheduler != nullptr && scheduler->mSource != nullptr)
        destination.emplace<SchedulerComponent>(*scheduler);
    const auto *attackCooldown = source.try_get<AttackCooldownComponent>();
    if (attackCooldown != nullptr && attackCooldown->mSource != nullptr)
        destination.emplace<AttackCooldownComponent>(*attackCooldown);
    if (const auto spawner = _findEntitySpawner())
        destination.emplace<SpawnActorComponent>(spawner);
    const auto *aura = source.try_get<MobEffectComponent>();
    if (aura != nullptr && aura->mNextTick)
        destination.emplace<MobEffectComponent>(*aura);
    if (const auto *teleport = source.try_get<TeleportComponent>())
        destination.emplace<TeleportComponent>(*teleport);
    destination.emplace<ActorEquipmentComponent>(*mEquipment);
    const auto *equipmentChanged = source.try_get<OnEquipmentChangedComponent>();
    if (equipmentChanged != nullptr && equipmentChanged->mItems != nullptr)
        destination.emplace<OnEquipmentChangedComponent>(*equipmentChanged);
}

void MobActor::_bindComponents() noexcept {
    ServerActor::_bindComponents();
    const auto entity = _entity();
    mBoxData = &entity.get<ActorDataBoundingBoxComponent>();
    mOffsets = &entity.get<OffsetsComponent>();
    mBreedableComponent = &entity.get<BreedableComponent>();
    mAgeableComponent = &entity.get<AgeableComponent>();
    mInteract = &entity.get<InteractComponent>();
    mGrowsCrop = entity.try_get<GrowsCropComponent>();
    mSitComponent = &entity.get<SitComponent>();
    mMountTamingComponent = &entity.get<MountTamingComponent>();
    mBreathing = &entity.get<BreathableComponent>();
    mNoActionTime = &entity.get<NoActionTimeComponent>();
    mEquipment = &entity.get<ActorEquipmentComponent>();
    mNavigation = &entity.get<NavigationComponent>();
    mMoveControl = &entity.get<MoveControlComponent>();
    mLookControl = &entity.get<LookControlComponent>();
    mJumpControl = &entity.get<JumpControlComponent>();
    mBodyControl = &entity.get<BodyControlComponent>();
    mLocalMoveVelocity = &entity.get<LocalMoveVelocityComponent>();
    mTravelSpeed = &entity.get<MovementSpeedComponent>();
    mJump = &entity.get<MobJumpComponent>();
}

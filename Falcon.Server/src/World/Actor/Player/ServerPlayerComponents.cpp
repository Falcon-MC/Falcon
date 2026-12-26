#include "World/Actor/Player/ServerPlayer.h"

#include "World/Actor/Player/PlayerInventoryComponent.h"
#include "World/Actor/Component/BrushEffectsCooldownComponent.h"
#include "World/Actor/Component/ControlSchemeComponent.h"
#include "World/Actor/Component/ElytraFlightTimeTicksComponent.h"
#include "World/Actor/Component/FallFlyTicksComponent.h"
#include "World/Actor/Component/GainedRaidOmenAtPositionComponent.h"
#include "World/Actor/Component/MovementEffectsComponent.h"
#include "World/Actor/Component/PlayerFlagComponents.h"
#include "World/Actor/Component/ScanForDolphinTimerComponent.h"
#include "World/Actor/Component/TimerComponent.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "Protocol/Packets/MobEffectPacket.h"

#include <algorithm>
#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

namespace {
    template <typename... Flags>
    void copyFlags(entt::handle source, entt::handle destination) {
        ((source.all_of<Flags>() ? (void) destination.emplace<Flags>() : (void) 0), ...);
    }

    template <typename Component>
    void copyOptional(entt::handle source, entt::handle destination) {
        if (const auto *component = source.try_get<Component>())
            destination.emplace<Component>(*component);
    }
}

void ServerPlayer::_copyComponentsTo(entt::handle destination) const {
    const entt::handle source = _entity();
    destination.emplace<PlayerInventoryComponent>(source.get<PlayerInventoryComponent>());
    destination.emplace<BreathableComponent>(*mBreathable);
    destination.emplace<PropertyComponent>(*mPropertyComponent);
    destination.emplace<DynamicPropertiesComponent>(*mDynamicPropertiesComponent);
    destination.emplace<UserEntityIdentifierComponent>(*mIdentity);
    destination.emplace<ActorGameTypeComponent>(*mGameType);
    destination.emplace<AbilitiesComponent>(*mAbilities);
    destination.emplace<ExhaustionComponent>(*mExhaustionCosts);
    destination.emplace<ItemInUseComponent>(*mItemInUse);
    destination.emplace<ActorItemCooldownsComponent>(*mCooldowns);
    destination.emplace<InsomniaComponent>(*mInsomnia);
    destination.emplace<SleepCounterComponent>(*mSleepCounter);
    destination.emplace<FogCommandComponent>(*mFog);
    destination.emplace<UnlockedRecipesServerComponent>(*mUnlockedRecipes);
    destination.emplace<WardenSpawnTrackerComponent>(*mWardenTracker);
    destination.emplace<ClientInputLockComponent>(*mInputLock);
    destination.emplace<SwimAmountComponent>(*mSwimAmount);
    destination.emplace<SneakingComponent>(*mSneaking);
    destination.emplace<MovementEffectsComponent>(source.get<MovementEffectsComponent>());
    destination.emplace<ScanForDolphinTimerComponent>(source.get<ScanForDolphinTimerComponent>());
    destination.emplace<FallFlyTicksComponent>(source.get<FallFlyTicksComponent>());
    destination.emplace<ControlSchemeComponent>(source.get<ControlSchemeComponent>());
    copyOptional<ElytraFlightTimeTicksComponent>(source, destination);
    copyOptional<BrushEffectsCooldownComponent>(source, destination);
    copyOptional<GainedRaidOmenAtPositionComponent>(source, destination);
    copyOptional<TimerComponent>(source, destination);
    copyFlags<IsShowingCreditsFlagComponent, PlayerIsSleepingFlagComponent, ServerPlayerTeleportingFlagComponent,
              ControlSchemeSetByCommandComponent>(source, destination);
}

void ServerPlayer::_bindComponents() noexcept {
    const entt::handle entity = _entity();
    mBreathable = &entity.get<BreathableComponent>();
    mPropertyComponent = &entity.get<PropertyComponent>();
    mDynamicPropertiesComponent = &entity.get<DynamicPropertiesComponent>();
    mIdentity = &entity.get<UserEntityIdentifierComponent>();
    mGameType = &entity.get<ActorGameTypeComponent>();
    mAbilities = &entity.get<AbilitiesComponent>();
    mExhaustionCosts = &entity.get<ExhaustionComponent>();
    mItemInUse = &entity.get<ItemInUseComponent>();
    mCooldowns = &entity.get<ActorItemCooldownsComponent>();
    mInsomnia = &entity.get<InsomniaComponent>();
    mSleepCounter = &entity.get<SleepCounterComponent>();
    mFog = &entity.get<FogCommandComponent>();
    mUnlockedRecipes = &entity.get<UnlockedRecipesServerComponent>();
    mWardenTracker = &entity.get<WardenSpawnTrackerComponent>();
    mInputLock = &entity.get<ClientInputLockComponent>();
    mSwimAmount = &entity.get<SwimAmountComponent>();
    mSneaking = &entity.get<SneakingComponent>();
}

ServerPlayer::ServerPlayer(const NetworkIdentifier &id, uint64_t runtimeId, PacketSender *sender)
        : Actor(runtimeId), mId(id), mLoginState(LoginState::Connecting),
          mInventory(*_entity().emplace<PlayerInventoryComponent>(std::make_shared<PlayerInventory>()).mInventory),
          mSender(sender) {
    _addKind<PlayerComponent>();
    const entt::handle entity = _entity();
    entity.emplace<BreathableComponent>(MAX_AIR_SUPPLY);
    entity.emplace<PropertyComponent>();
    entity.emplace<DynamicPropertiesComponent>();
    entity.emplace<UserEntityIdentifierComponent>();
    entity.emplace<ActorGameTypeComponent>();
    entity.emplace<AbilitiesComponent>();
    entity.emplace<ExhaustionComponent>(mDefinition.getExhaustionCosts());
    entity.emplace<ItemInUseComponent>();
    entity.emplace<ActorItemCooldownsComponent>();
    entity.emplace<InsomniaComponent>();
    entity.emplace<SleepCounterComponent>();
    entity.emplace<FogCommandComponent>();
    entity.emplace<UnlockedRecipesServerComponent>();
    entity.emplace<WardenSpawnTrackerComponent>();
    entity.emplace<ClientInputLockComponent>();
    entity.emplace<SwimAmountComponent>();
    entity.emplace<SneakingComponent>();
    entity.emplace<MovementEffectsComponent>();
    entity.emplace<ScanForDolphinTimerComponent>();
    entity.emplace<FallFlyTicksComponent>();
    entity.emplace<ControlSchemeComponent>();
    ServerPlayer::_bindComponents();
    _updatePortalTimers();
    getEffects().setEventCallback([this](const MobEffectInstance &effect, MobEffectEvent event) {
        if (mSender == nullptr || !mEffectsNetworkReady)
            return;

        MobEffectPacket packet;
        packet.mRuntimeActorId = getRuntimeId();
        packet.mEvent = event == MobEffectEvent::Add      ? MobEffectPacket::Event::Add
                        : event == MobEffectEvent::Modify ? MobEffectPacket::Event::Modify
                                                          : MobEffectPacket::Event::Remove;
        packet.mEffectId = (int32_t) effect.mId;
        packet.mAmplifier = event == MobEffectEvent::Remove ? 0 : effect.mAmplifier;
        packet.mParticles = event == MobEffectEvent::Remove ? false : effect.mParticles;
        packet.mDuration = event == MobEffectEvent::Remove ? 0 : effect.mDuration;
        // only effects used by movement prediction go back into the input history
        if (effect.mId == MobEffectId::Speed || effect.mId == MobEffectId::Slowness
            || effect.mId == MobEffectId::JumpBoost || effect.mId == MobEffectId::Levitation
            || effect.mId == MobEffectId::SlowFalling || effect.mId == MobEffectId::Weaving)
            packet.mTick = std::max<int64_t>(0, getMovementInputs().lastProcessedTick());
        packet.mAmbient = event == MobEffectEvent::Remove ? false : effect.mAmbient;
        mSender->sendPacketTo(mId, packet);
        awaitMovementChange();
    });
}

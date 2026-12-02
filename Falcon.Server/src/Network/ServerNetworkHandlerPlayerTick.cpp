#include "Network/ServerNetworkHandler.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/PlayerPushRequestComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/FurnaceSystem.h"
#include "World/Item/ChemistryStickItem.h"
#include "World/Item/ElytraItem.h"
#include "World/Level/Level.h"
#include "World/Actor/FreezingSystem.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/MapHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>

namespace {
    const int32_t BREAKING_FX_INTERVAL = 5;

    class ProfiledPlayerScope {
    public:
        ProfiledPlayerScope(Profiler &profiler, const ServerPlayer &player)
                : mProfiler(profiler), mPlayer(player), mActive(profiler.isActive()),
                  mChunksBefore(mActive ? player.getSentChunkCount() : 0),
                  mStart(mActive ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}

        ~ProfiledPlayerScope() {
            if (!mActive)
                return;

            const double elapsed =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mStart).count();

            mProfiler.recordPlayer(mPlayer.getName(), elapsed,
                                   (uint32_t) (mPlayer.getSentChunkCount() - mChunksBefore));
        }

    private:
        Profiler &mProfiler;
        const ServerPlayer &mPlayer;
        bool mActive;
        size_t mChunksBefore;
        std::chrono::steady_clock::time_point mStart;
    };
}

bool ServerNetworkHandler::_applyPendingPlayerMove(ServerPlayer &player) {
    EventSignal<PlayerMoveBeforeEvent> &move = mEventBus.before().mPlayerMove;
    if (player.hasPendingMove() && player.getPendingMovePosition() != player.getPosition() && move.hasSubscribers()) {
        PlayerMoveBeforeEvent moveEvent(player, player.getPosition(), player.getPendingMovePosition());
        move.emit(moveEvent);

        if (moveEvent.isCancelled())
            player.teleport(*this, moveEvent.mFrom);
        else if (moveEvent.mToChanged)
            player.teleport(*this, moveEvent.mTo);
    }

    if (player.hasPendingMove()) {
        const int32_t gameType = player.getGameType();

        if (gameType == (int32_t) GameType::Survival || gameType == (int32_t) GameType::Adventure) {
            MovementHandler::handleMovement(*this, player, player.getPendingMovePosition(),
                                            player.getPendingMoveRotation());
        } else {
            const Vector3f previous = player.getPosition();
            player.setPosition(player.getPendingMovePosition());
            player.setRotation(player.getPendingMoveRotation());
            player.setOnGround(player.hasSimulatedGround()
                                       ? player.isSimulatedOnGround()
                                       : MovementHandler::checkGroundState(getLevelFor(player), previous,
                                                                           player.getPosition(), &player));
        }
        player.clearPendingMove();
        return true;
    }
    return false;
}

void ServerNetworkHandler::_tickPlayer(ServerPlayer &player) {
    if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || player.isWatchingEndCredits())
        return;

    ProfiledPlayerScope playerScope(mProfiler, player);

    const bool wasOnFire = player.isOnFire();
    player.tickGroundTracking();

    ServerPlayerMovementComponent &inputs = player.getMovementInputs();
    inputs.beginTick(mCurrentTick, mProperties.getPlayerTickThrottledMaxTickCredits(),
                     mProperties.getPlayerTickThrottledInputBatchSize());
    const double previousTickMs = mTickDurationSamples.empty() ? 0.0 : mTickDurationSamples.back();
    // vehicles still travel in tickActors; several rider inputs here would overwrite their controls
    const size_t steps = player.isRiding() ? 1 : 1 + ServerPlayerMovementComponent::catchupSteps(previousTickMs);
    const auto applyFlightRequest = [&](bool flying) {
        // flight permission can change while a validated request waits for its movement input
        if (!player.canToggleFlight())
            return;
        MovementHandler::requestFlight(*this, player.getNetworkIdentifier(), player, flying);
    };
    size_t committedInputs = 0;
    entt::handle pushEntity;
    Vector3f pushPosition;
    for (size_t step = 0; step < steps; ++step) {
        if (player.isDead() || player.isAwaitingDimensionAck()) {
            inputs.clearPending();
            break;
        }
        const auto packet = inputs.takeNext();
        if (packet == nullptr)
            break;
        bool flying;
        while (inputs.takeFlightRequest(packet->mTick, false, flying))
            applyFlightRequest(flying);
        const auto inputEntity = player.getLevelEntity();
        const bool wasRiding = player.isRiding();
        MovementHandler::handlePlayerAuthInput(*this, player.getNetworkIdentifier(), player, *packet);
        // collision state, position and plugin cancellation settle before the next replay step
        if (_applyPendingPlayerMove(player)) {
            ++committedInputs;
            if (committedInputs == 1 && !wasRiding && !player.isRiding() && inputEntity == player.getLevelEntity()) {
                pushEntity = inputEntity;
                pushPosition = player.getPosition();
            }
        }
        while (inputs.takeFlightRequest(packet->mTick, true, flying))
            applyFlightRequest(flying);
    }

    for (const auto &dropped: inputs.takeDropped())
        BlockActionHandler::resyncDroppedInput(*this, player, *dropped);

    player.tickCombat(1);
    player.tickItemCooldowns(mCurrentTick);
    player.getWardenSpawnTracker().tick();
    player.tickShield(*this);
    player.tickSpinAttack(*this);
    ElytraItem::tickGliding(*this, player);
    FurnaceSystem::tick(*this, player);

    const bool committedOtherMove = _applyPendingPlayerMove(player);
    // only a single committed input maps to the ordinary world movement phase
    if (!committedOtherMove && committedInputs == 1 && pushEntity == player.getLevelEntity() && pushEntity
        && !player.isSpectator() && !player.isRiding() && player.getPosition() == pushPosition) {
        pushEntity.emplace_or_replace<PlayerPushRequestComponent>(mCurrentTick, pushPosition);
        mPostMovePlayerPushes.push_back({player.getNetworkIdentifier(),
                                        {player.getUniqueId(), pushEntity.registry(), pushEntity.entity()}});
    }

    _handleVoidDamage(player);
    _handleSuffocationDamage(player);
    const bool inWater = MovementHandler::tickFluidEffects(*this, player);
    BlockContactSystem::tick(*this, player);

    const bool fireTickDamage = !player.isDead() && player.tickFire();

    if (player.isCreative() && player.getFireTicks() > 1)
        player.setFireTicks(1);

    if (fireTickDamage && !player.isCreative()
        && !player.isSpectator() && !player.hasEffect(MobEffectId::FireResistance))
        hurt(player, 1.0f, ActorDamageSource::environment("death.attack.inFire", player.getName()));

    if (wasOnFire != player.isOnFire())
        _sendEntityData(player);

    _tickItemUse(player);

    if (player.isSpawned()) {
        MapHandler::tickPlayer(*this, player);
        ChemistryStickItem::tickPlayer(*this, player, inWater);
    }

    RecipeUnlockSystem::tick(*this, player);

    if (player.isSpawned())
        FreezingSystem::tick(*this, player);
    const bool effectAttributesDirty = player.getEffects().consumeAttributesDirty();
    const bool effectStateChanged = player.isSpawned() && player.tickEffects(1);
    if (player.isSpawned() && (effectAttributesDirty || effectStateChanged)) {
        _sendAttributes(player);
        _sendEntityData(player);
    }

    player.getRaidState().tick(*this, player);
    player.getDebugHud().tick(*this, player);
    player.getBossBars().tick(*this, player);

    if (player.isBreakingBlock()) {
        const Vector3i breakingPosition = player.getBreakingBlockPosition();
        if (!BlockActionHandler::canBreakBlock(*this, player, breakingPosition)) {
            BlockActionHandler::stopBreakingBlock(*this, player);
        } else {
            BlockActionHandler::continueBreakingBlock(*this, player);

            if (player.isBreakingBlock() && player.getBreakingFxTicker() % BREAKING_FX_INTERVAL == 0)
                BlockActionHandler::sendBreakingFx(*this, player);
        }
    }

    player.tickSpawnInvulnerability();

    const bool wasSprinting = player.getFlags().get(ActorFlag::Sprinting);
    const bool naturalRegeneration = player.isSpawned() && player.isHungerEnabled()
                                     && getWorldFor(player).getOverworld().getGameRules().getBool("naturalregeneration");
    const bool hungerChanged = player.isSpawned()
                               && player.tickHunger(1, (int) mProperties.getDifficulty(), naturalRegeneration);
    if (hungerChanged)
        _sendAttributes(player);
    if (player.isSpawned() && player.refreshVisibleEffects())
        _sendEntityData(player);

    if (player.consumeStarveDamage())
        hurt(player, 1.0f,
             ActorDamageSource::environment("death.attack.starve", player.getName()).withoutArmor().withoutCooldown());
    if (wasSprinting != player.getFlags().get(ActorFlag::Sprinting))
        _sendEntityData(player);

    if (!player.hasChunkPosition())
        return;

    mProfiler.beginSection(ProfilerSection::ChunkStreaming);
    _sendChunks(player);
    _checkTerrainReady(player);
    mProfiler.endSection(ProfilerSection::ChunkStreaming);
}

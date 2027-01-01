#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "Network/Handler/InventoryHandler.h"

#include "Core/Debug/BedrockLog.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorMovementTickNeededComponent.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Movement/GlidingCollisionDamageSystem.h"
#include "World/Actor/Movement/PostImpulseFallDamageSystem.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/Vehicle/BoatActor.h"
#include "World/Actor/Vehicle/MinecartActor.h"
#include "World/Actor/Component/PushActorsRequestComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/FurnaceSystem.h"
#include "World/Item/ChemistryStickItem.h"
#include "World/Item/ElytraItem.h"
#include "World/Item/SpearItem.h"
#include "World/Level/Level.h"
#include "World/Actor/FreezingSystem.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/MapHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <vector>

namespace {
    const int32_t BREAKING_FX_INTERVAL = 5;

    ServerActor *catchupVehicle(ServerNetworkHandler &owner, const ServerPlayer &player) {
        auto *vehicle = owner.getActor(player.getVehicleId());
        if (vehicle == nullptr || !vehicle->isAlive() || vehicle->isExpired())
            return nullptr;

        const auto riderEntity = player.getLevelEntity();
        const auto vehicleEntity = std::as_const(*vehicle).getLevelEntity();
        if (!riderEntity || !vehicleEntity || riderEntity.registry() != vehicleEntity.registry()
            || !player.sharesLevelWith(*vehicle))
            return nullptr;

        if (vehicleEntity.any_of<BoatFlagComponent, MinecartFlagComponent>()) {
            const auto &passengers = vehicle->getPassengers();
            return std::find(passengers.begin(), passengers.end(), player.getUniqueId()) != passengers.end()
                           ? vehicle : nullptr;
        }

        return RideControlSystem::catchupMount(owner, player);
    }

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
            const bool wasOnGround = player.isOnGround();
            player.setPosition(player.getPendingMovePosition());
            player.setRotation(player.getPendingMoveRotation());
            player.setOnGround(player.hasSimulatedGround()
                                       ? player.isSimulatedOnGround()
                                       : MovementHandler::checkGroundState(getLevelFor(player), previous,
                                                                           player.getPosition(), &player));
            // no fall hurts it, its critical hits and its mace still count one
            MovementHandler::trackFall(player, wasOnGround, player.getPosition().y - previous.y);
        }
        player.clearPendingMove();
        return true;
    }
    return false;
}

ServerNetworkHandler::PlayerMovementInputResult ServerNetworkHandler::_consumePlayerMovementInput(ServerPlayer &player) {
    auto &inputs = player.getMovementInputs();
    if (player.isDead() || player.isAwaitingDimensionAck())
        inputs.clearPending();

    const auto packet = inputs.takeNext();
    bool committed = false;
    if (packet != nullptr) {
        const auto applyFlightRequests = [&](bool inclusive) {
            bool flying;
            while (inputs.takeFlightRequest(packet->mTick, inclusive, flying)) {
                if (player.canToggleFlight())
                    MovementHandler::requestFlight(*this, player.getNetworkIdentifier(), player, flying);
            }
        };
        applyFlightRequests(false);

        const auto entity = player.getLevelEntity();
        const DimensionType dimension = player.getDimension();
        const bool wasRiding = player.isRiding();
        const Vector3f from = player.getPosition();
        const bool wasOnGround = player.isOnGround();
        MovementHandler::handlePlayerAuthInput(*this, player.getNetworkIdentifier(), player, *packet);
        committed = _applyPendingPlayerMove(player);
        if (mProperties.getPredictedKnockback())
            player.getPredictedKnockback().noteInput(*this, player, *packet, from, wasOnGround);
        else
            // one move for each input: with a single one a tick, two inputs that arrive together make the player jump
            broadcastPlayerMove(player);
        const Vector3f position = player.getPosition();
        applyFlightRequests(true);

        if (committed && entity && entity == player.getLevelEntity() && dimension == player.getDimension()
            && position == player.getPosition() && !wasRiding && !player.isRiding() && !player.isSpectator()) {
            entity.emplace_or_replace<PushActorsRequestComponent>(mCurrentTick, position);
            mPostMovePlayerPushes.push_back({player.getNetworkIdentifier(),
                                            {player.getUniqueId(), entity.registry(), entity.entity(), dimension}});
        }
    }

    for (const auto &dropped: inputs.takeDropped())
        BlockActionHandler::resyncDroppedInput(*this, player, *dropped);
    if (committed)
        return PlayerMovementInputResult::Committed;
    return packet != nullptr ? PlayerMovementInputResult::Consumed : PlayerMovementInputResult::Empty;
}

void ServerNetworkHandler::_tickPlayerMovementCatchup() {
    if (mPlayerMovementCatchup.empty())
        return;

    const double previousTickMs = mTickDurationSamples.empty() ? 0.0 : mTickDurationSamples.back();
    const size_t rounds = ServerPlayerMovementComponent::catchupSteps(previousTickMs);
    struct RiderMovement {
        NetworkIdentifier mNetworkId;
        uint64_t mRiderId;
        ActorTickMembership mVehicle;
    };
    std::vector<RiderMovement> mounts;
    const auto resolveMount = [this](const ActorTickMembership &queued) -> ServerActor * {
        auto *mount = getActor(queued.mUniqueId);
        if (mount == nullptr)
            return nullptr;
        const auto entity = mount->getLevelEntity();
        return entity && entity.registry() == queued.mRegistry && entity.entity() == queued.mEntity
                               && mount->getDimension() == queued.mDimension
                       ? mount : nullptr;
    };
    mNetworkHandler->cork();
    for (size_t round = 0; round < rounds && !mPlayerMovementCatchup.empty(); ++round) {
        mounts.clear();
        std::erase_if(mPlayerMovementCatchup, [&](const std::pair<NetworkIdentifier, uint64_t> &entry) {
            auto *player = _getPlayer(entry.first);
            if (player == nullptr || player->getRuntimeId() != entry.second
                || player->getLoginState() < ServerPlayer::LoginState::StartGameSent
                || player->isWatchingEndCredits())
                return true;

            ActorTickMembership vehicle{};
            bool stagesBoatInput = false;
            if (player->isRiding()) {
                auto *mount = catchupVehicle(*this, *player);
                if (mount == nullptr)
                    return true;
                const auto entity = mount->getLevelEntity();
                vehicle = {mount->getUniqueId(), entity.registry(), entity.entity(), mount->getDimension()};
                stagesBoatInput = entity.all_of<BoatFlagComponent>()
                                  && mount->getPassengers().front() == player->getUniqueId();
                if (stagesBoatInput)
                    entity.emplace_or_replace<VehicleInputIntentComponent>(player->getUniqueId());
            }

            PlayerMovementInputResult result = PlayerMovementInputResult::Empty;
            try {
                result = _consumePlayerMovementInput(*player);
            } catch (const std::exception &exception) {
                LOG_ERROR(LogAreaID::Network, "Unhandled exception while moving %s: %s", player->getName().c_str(),
                          exception.what());
                player->getMovementInputs().clearPending();
                _disconnect(entry.first, DisconnectReason::Unknown, "disconnectionScreen.internalError.cantConnect");
            }
            if (stagesBoatInput && result != PlayerMovementInputResult::Committed) {
                if (auto *mount = resolveMount(vehicle))
                    mount->getLevelEntity().remove<VehicleInputIntentComponent>();
            }
            if (result == PlayerMovementInputResult::Empty)
                return true;

            mPlayerIndexDirty = true;
            if (result == PlayerMovementInputResult::Committed && vehicle.mRegistry != nullptr) {
                if (auto *mount = resolveMount(vehicle)) {
                    mount->getLevelEntity().get_or_emplace<ActorMovementTickNeededComponent>();
                    mounts.push_back({entry.first, entry.second, vehicle});
                }
            }

            const auto &inputs = player->getMovementInputs();
            return inputs.credits() == 0 || inputs.pendingCount() == 0;
        });

        for (const auto &move: mounts) {
            auto *rider = _getPlayer(move.mNetworkId);
            auto *mount = resolveMount(move.mVehicle);
            if (rider == nullptr || rider->getRuntimeId() != move.mRiderId || mount == nullptr
                || catchupVehicle(*this, *rider) != mount)
                continue;

            const auto entity = mount->getLevelEntity();
            if (entity.remove<ActorMovementTickNeededComponent>() == 0)
                continue;
            if (entity.all_of<MinecartFlagComponent>())
                static_cast<MinecartActor &>(*mount).tickMovementCatchup(*this);
            else if (entity.all_of<BoatFlagComponent>())
                static_cast<BoatActor &>(*mount).tickMovementCatchup(*this);
            else
                RideControlSystem::tickMovementCatchup(*this, static_cast<MobActor &>(*mount), *rider);
        }
        // Remove a request whose rider dismounted or transferred after admission.
        for (const auto &move: mounts) {
            if (auto *mount = resolveMount(move.mVehicle))
                mount->getLevelEntity().remove<ActorMovementTickNeededComponent, VehicleInputIntentComponent>();
        }

        // All admitted movement is committed before the round's push pass.
        _applyPostMovePlayerPushes();
    }
    mNetworkHandler->uncork();
}

void ServerNetworkHandler::pumpMovementCatchup() {
    if (!mIsListening || mSimulationPaused || mPlayerMovementCatchup.empty())
        return;

    _tickPlayerMovementCatchup();
    mNetworkHandler->cork();
    for (auto &entry: mPlayers)
        broadcastPlayerMove(entry.second);
    mNetworkHandler->uncork();
}

void ServerNetworkHandler::_tickPlayer(ServerPlayer &player) {
    if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || player.isWatchingEndCredits())
        return;

    ProfiledPlayerScope playerScope(mProfiler, player);

    if (player.isWaitingForRide())
        _resumeRide(player);

    const bool wasOnFire = player.isOnFire();
    player.tickGroundTracking();

    ServerPlayerMovementComponent &inputs = player.getMovementInputs();
    inputs.beginTick(mCurrentTick, mProperties.getPlayerTickThrottledMaxTickCredits(),
                     mProperties.getPlayerTickThrottledInputBatchSize());
    _consumePlayerMovementInput(player);

    player.tickCombat(1);
    player.tickItemCooldowns(mCurrentTick);
    player.getWardenSpawnTracker().tick();
    player.tickShield(*this);
    player.tickSpinAttack(*this);
    InventoryHandler::tickHiddenArmor(*this, player);
    InventoryHandler::tickHeldItem(*this, player);
    ElytraItem::tickGliding(*this, player);
    FurnaceSystem::tick(*this, player);

    if (_applyPendingPlayerMove(player)) {
        if (const auto entity = player.getLevelEntity())
            entity.remove<PushActorsRequestComponent>();
    }

    if (inputs.credits() != 0 && inputs.pendingCount() != 0
        && (!player.isRiding() || catchupVehicle(*this, player) != nullptr))
        mPlayerMovementCatchup.emplace_back(player.getNetworkIdentifier(), player.getRuntimeId());

    _handleVoidDamage(player);
    _handleSuffocationDamage(player);
    const bool inWater = MovementHandler::tickFluidEffects(*this, player);
    PostImpulseFallDamageSystem::tick(*this, player);
    GlidingCollisionDamageSystem::tick(*this, player);
    BlockContactSystem::tick(*this, player);

    const bool fireTickDamage = !player.isDead() && player.tickFire();

    if (player.isCreative() && player.getFireTicks() > 1)
        player.setFireTicks(1);

    if (fireTickDamage && !player.isCreative()
        && !player.isSpectator() && !player.hasEffect(MobEffectId::FireResistance))
        hurt(player, 1.0f, ActorDamageSource::environment("death.attack.inFire", player.getName()));

    if (wasOnFire != player.isOnFire())
        _sendEntityData(player);

    // keep the displacement for charges from players ticking after this one
    if (const auto entity = player.getLevelEntity()) {
        const Vector3f &at = player.getPosition();
        const Vector3f &from = player.getPreviousPosition();
        entity.get_or_emplace<PostTickPositionDeltaComponent>() =
                {mCurrentTick, at, Vector3f(at.x - from.x, at.y - from.y, at.z - from.z)};
    }
    _tickItemUse(player);
    // the move of this tick has been read: the next one counts from here
    player.keepPreviousPosition();

    if (player.isSpawned()) {
        MapHandler::tickPlayer(*this, player);
        ChemistryStickItem::tickPlayer(*this, player, inWater);
    }

    RecipeUnlockSystem::tick(*this, player);

    if (player.isSpawned())
        FreezingSystem::tick(*this, player);
    const bool effectAttributesDirty = player.getEffects().consumeAttributesDirty();
    const bool effectStateChanged = player.isSpawned() && player.getEffects().tick(1, this);
    if (player.isSpawned() && (effectAttributesDirty || effectStateChanged)) {
        _sendAttributes(player);
        _sendEntityData(player, OwnFlags::WhenChanged);
    }

    player.tickDefinition(*this);
    player.getRaidState().tick(*this, player);
    player.getDebugHud().tick(*this, player);
    player.getBossBars().tick(*this, player);

    if (player.isBreakingBlock()) {
        if (mCurrentTick <= player.getBreakStartTick()
            && !BlockActionHandler::canBreakBlock(*this, player, player.getBreakingBlockPosition())) {
            BlockActionHandler::stopBreakingBlock(*this, player);
        } else {
            BlockActionHandler::continueBreakingBlock(*this, player);

            if (player.isBreakingBlock()) {
                const int32_t elapsed = player.getBreakingFxTicker();
                const int64_t phase = (int64_t) (player.getRuntimeId() % BREAKING_FX_INTERVAL);
                // the first hit gives immediate feedback; spread periodic effects across ticks
                if (elapsed == 0 || (elapsed >= 3 && mCurrentTick % BREAKING_FX_INTERVAL == phase))
                    BlockActionHandler::sendBreakingFx(*this, player);
            }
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
        _sendEntityData(player, OwnFlags::WhenChanged);

    if (player.consumeStarveDamage())
        hurt(player, 1.0f,
             ActorDamageSource::environment("death.attack.starve", player.getName()));
    if (wasSprinting != player.getFlags().get(ActorFlag::Sprinting))
        _sendEntityData(player);

    if (!player.hasChunkPosition())
        return;

    mProfiler.beginSection(ProfilerSection::ChunkStreaming);
    _sendChunks(player);
    _checkTerrainReady(player);
    mProfiler.endSection(ProfilerSection::ChunkStreaming);
}

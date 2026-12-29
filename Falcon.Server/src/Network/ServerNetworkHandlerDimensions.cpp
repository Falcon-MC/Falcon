#include <chrono>
#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/Handler/MapHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/ShowCreditsPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
    void appendPlayerTickColumns(const std::vector<int64_t> &centers, int tickDistance,
                                 std::vector<int64_t> &columns) {
        // adjacent centers are a cheap density sample: skip the row table for scattered players
        size_t nearby = 0;
        for (size_t i = 1; i < centers.size(); ++i) {
            const int64_t from = centers[i - 1];
            const int64_t to = centers[i];
            const int32_t dx = ChunkStreamHandler::unpackChunkX(to) - ChunkStreamHandler::unpackChunkX(from);
            const int32_t dz = ChunkStreamHandler::unpackChunkZ(to) - ChunkStreamHandler::unpackChunkZ(from);
            if (std::abs(dx) <= tickDistance && std::abs(dz) <= tickDistance)
                ++nearby;
        }
        if (nearby * 8 < centers.size()) {
            const size_t span = (size_t) (2 * tickDistance + 1);
            columns.reserve(centers.size() * span * span);
            for (const int64_t center: centers) {
                const int32_t centerX = ChunkStreamHandler::unpackChunkX(center);
                const int32_t centerZ = ChunkStreamHandler::unpackChunkZ(center);
                for (int32_t dx = -tickDistance; dx <= tickDistance; ++dx) {
                    for (int32_t dz = -tickDistance; dz <= tickDistance; ++dz)
                        columns.push_back(BlockTickingQueue::column(centerX + dx, centerZ + dz));
                }
            }
            return;
        }

        // one bit per z in each 64-column row segment, keeping first activation order
        std::unordered_map<int64_t, uint64_t> covered;
        for (const int64_t center: centers) {
            const int32_t centerX = ChunkStreamHandler::unpackChunkX(center);
            const int32_t centerZ = ChunkStreamHandler::unpackChunkZ(center);
            const int32_t lastZ = centerZ + tickDistance;

            for (int32_t x = centerX - tickDistance; x <= centerX + tickDistance; ++x) {
                for (int32_t z = centerZ - tickDistance; z <= lastZ;) {
                    const int32_t offset = z & 63;
                    const int32_t count = std::min(lastZ - z + 1, 64 - offset);
                    const uint64_t mask = (UINT64_MAX >> (64 - count)) << offset;
                    uint64_t &row = covered[BlockTickingQueue::column(x, z >> 6)];
                    uint64_t fresh = mask & ~row;
                    row |= mask;
                    const int32_t rowZ = z - offset;

                    while (fresh != 0) {
                        columns.push_back(BlockTickingQueue::column(x, rowZ + std::countr_zero(fresh)));
                        fresh &= fresh - 1;
                    }
                    z += count;
                }
            }
        }
    }

    bool updateActiveColumns(World &world, Level &level, std::vector<int64_t> centers, int tickDistance) {
        World::ActiveView &view = world.mActiveViews[level.getDimensionId()];
        if (view.mTickDistance == tickDistance && view.mCenters == centers)
            return false;

        // preserve each dimension's player order for resuming deferred block updates
        view.mTickDistance = tickDistance;
        view.mCenters = std::move(centers);
        std::vector<int64_t> activeColumns;
        appendPlayerTickColumns(view.mCenters, tickDistance, activeColumns);
        world.getTickingAreas().appendColumns(level.getDimensionType(), activeColumns);
        level.setActiveColumns(std::move(activeColumns));
        return true;
    }
}

Level &ServerNetworkHandler::getDimension(DimensionType dimension) {
    return mWorlds.getDefault().getLevel(dimension);
}

World &ServerNetworkHandler::getWorldFor(const Actor &actor) {
    World *world = mWorlds.find(actor.getWorldId());
    return world == nullptr ? mWorlds.getDefault() : *world;
}

World &ServerNetworkHandler::getWorldOf(const Level &level) {
    World *world = mWorlds.find(level.getWorldId());
    return world == nullptr ? mWorlds.getDefault() : *world;
}

Level &ServerNetworkHandler::getLevelFor(const Actor &actor) {
    return getWorldFor(actor).getLevel(actor.getDimension());
}

std::vector<Level *> ServerNetworkHandler::getLevels() {
    std::vector<Level *> levels;
    for (World *world: mWorlds.getWorlds()) {
        for (Level *level: world->getLevels())
            levels.push_back(level);
    }
    return levels;
}

void ServerNetworkHandler::_tickOverworld(World &world) {
    Level &level = world.getOverworld();

    mProfiler.beginSection(ProfilerSection::ChunkDrain);
    level.drainCompletedChunks();
    mProfiler.endSection(ProfilerSection::ChunkDrain);

    mProfiler.beginSection(ProfilerSection::ChunkPopulation);
    level.processGeneratedChanges();

    const std::vector<int64_t> repopulated = level.consumeRepopulatedChunks();
    if (!repopulated.empty()) {
        for (auto &entry: mPlayers) {
            ServerPlayer &player = entry.second;
            if (!player.isSpawned() || !player.isIn(level))
                continue;

            for (const int64_t hash: repopulated)
                ChunkStreamHandler::invalidateChunk(player, hash);
        }
    }
    mProfiler.endSection(ProfilerSection::ChunkPopulation);

    const int tickDistance = mProperties.getTickDistance();
    std::vector<int64_t> centers;

    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || !player.isIn(level))
            continue;

        const int32_t centerX = (int32_t) std::floor(player.getPosition().x) >> 4;
        const int32_t centerZ = (int32_t) std::floor(player.getPosition().z) >> 4;
        centers.push_back(((int64_t) centerX << 32) | (uint32_t) centerZ);
    }

    std::sort(centers.begin(), centers.end());
    centers.erase(std::unique(centers.begin(), centers.end()), centers.end());

    const bool viewMoved = updateActiveColumns(world, level, std::move(centers), tickDistance)
                           || mState->mDeferredUnloads.contains(&level);

    // square simulation corners may never enter a player's view; retry when terrain actually arrives
    const std::vector<int64_t> residentColumns = level.takeNewlyResidentActiveColumns();
    if (viewMoved || !residentColumns.empty()) {
        mProfiler.beginSection(ProfilerSection::ActorPersistence);
        if (viewMoved) {
            syncActorPersistence(level, level.getActiveColumnOrder());
        } else {
            auto &loaded = world.getActorLoadedChunks(DimensionType::Overworld);
            const auto &active = level.getActiveColumns();
            for (const int64_t column: residentColumns) {
                if (active.count(column) != 0)
                    _loadActiveColumnActors(level, loaded, column);
            }
        }
        mProfiler.endSection(ProfilerSection::ActorPersistence);
    }

    mProfiler.beginSection(ProfilerSection::Fluids);
    level.tick();
    mProfiler.endSection(ProfilerSection::Fluids);

    _tickVillages(level);
    MapHandler::tickFrames(*this, world);

    mProfiler.beginSection(ProfilerSection::FluidBroadcast);
    _broadcastFluidChanges(level);
    mProfiler.endSection(ProfilerSection::FluidBroadcast);
}

void ServerNetworkHandler::_broadcastFluidChanges(Level &level) {
    const auto changes = level.consumeFluidChanges();
    if (changes.empty())
        return;

    const BlockActionHandler::ViewerBatch viewerBatch(*this);
    for (const Level::FluidChange &change: changes) {
        UpdateBlockPacket update;
        update.mBlockPosition = change.position;
        update.mRuntimeId = change.runtimeId;
        update.mFlags = UpdateBlockPacket::Flag::All;
        update.mDataLayer = (uint32_t) change.layer;
        BlockActionHandler::broadcastToViewers(*this, level,
                                               Vector3f((float) change.position.x + 0.5f,
                                                        (float) change.position.y + 0.5f,
                                                        (float) change.position.z + 0.5f),
                                               update);
    }
}

void ServerNetworkHandler::_tickVillages(Level &level) {
    VillageManager &villages = level.getVillageManager();
    villages.tick(*this, level, mCurrentTick);

    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || !player.isIn(level))
            continue;
        villages.tickVillagesNear(*this, level, mCurrentTick, player.getPosition(), mProperties.getTickDistance());
    }
}

void ServerNetworkHandler::_tickDimension(World &world, Level &level) {
    level.drainCompletedChunks();
    level.processGeneratedChanges();

    const std::vector<int64_t> repopulated = level.consumeRepopulatedChunks();
    if (!repopulated.empty()) {
        for (auto &entry: mPlayers) {
            ServerPlayer &player = entry.second;
            if (!player.isSpawned() || !player.isIn(level))
                continue;

            for (const int64_t hash: repopulated)
                ChunkStreamHandler::invalidateChunk(player, hash);
        }
    }

    const int tickDistance = mProperties.getTickDistance();
    std::vector<int64_t> centers;
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || !player.isIn(level))
            continue;

        const int32_t centerX = (int32_t) std::floor(player.getPosition().x) >> 4;
        const int32_t centerZ = (int32_t) std::floor(player.getPosition().z) >> 4;
        centers.push_back(ChunkStreamHandler::packChunk(centerX, centerZ));
    }

    updateActiveColumns(world, level, std::move(centers), tickDistance);
    syncActorPersistence(level, level.getActiveColumnOrder());
    level.tick();
    if (level.getDimensionType() == DimensionType::TheEnd)
        world.getDragonFight().tick(*this, level);
    _tickVillages(level);
    _broadcastFluidChanges(level);
    _processChunkUnloads(level);
}

namespace {
    const std::chrono::milliseconds LATE_TICK{40};
    const int32_t PACK_HOLD_TICKS = 100;
}

// actors leave only with their column: one walking out alone keeps ticking there, its chunk resident
void ServerNetworkHandler::_processChunkUnloads(Level &level) {
    std::unordered_set<int64_t> occupied;
    const auto occupy = [&](const Actor &actor) {
        if (!actor.isIn(level))
            return;

        const Vector3f position = actor.getPosition();
        const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
        const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
        occupied.insert(((int64_t) chunkX << 32) | (uint32_t) chunkZ);
    };

    for (auto &entry: mActors)
        occupy(*entry.second);
    for (const std::unique_ptr<ItemActor> &item: mItemEntities)
        occupy(*item);

    level.setOccupiedColumns(std::move(occupied));
    level.processDeferredSaves();
    level.processChunkUnloads();
    // housekeeping waits for a tick that is not already late
    if (mLastTickLate)
        mPackHoldTicks = PACK_HOLD_TICKS;
    else if (mPackHoldTicks > 0)
        --mPackHoldTicks;
    // a busy stretch reads the same chunks again and again: packed, they would be unpacked the next tick
    if (mPackHoldTicks == 0 && std::chrono::steady_clock::now() - mTickStarted < LATE_TICK)
        level.packIdleChunks();
}

void ServerNetworkHandler::leaveTheEnd(ServerPlayer &player) {
    if (player.isWatchingEndCredits())
        return;

    if (!player.hasSeenEndCredits() && !player.isSimulated()) {
        player.setWatchingEndCredits(true);
        player.clearPendingMove();
        player.getMovementInputs().clearPending();
        ShowCreditsPacket credits;
        credits.mRuntimeActorId = player.getRuntimeId();
        sendPacketTo(player.getNetworkIdentifier(), credits);
        return;
    }

    Level *destination = nullptr;
    std::optional<Vector3i> anchor;
    const Vector3f spawn = _respawnPositionFor(player, destination, anchor);
    // the anchor supplies a return point without spending a respawn charge
    if (destination->getDimensionType() != DimensionType::TheEnd) {
        changePlayerLevel(player, *destination, spawn, DimensionChangeCause::Portal);
    } else {
        Level &overworld = getWorldFor(player).getOverworld();
        changePlayerLevel(player, overworld, overworld.getSpawnPositionForPlayer(), DimensionChangeCause::Portal);
    }
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ShowCreditsPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !player->isWatchingEndCredits()
        || player->getDimension() != DimensionType::TheEnd || packet.mRuntimeActorId != player->getRuntimeId()
        || packet.mStatus != ShowCreditsPacket::Status::EndCredits)
        return;

    player->setWatchingEndCredits(false);
    player->markEndCreditsSeen();
    leaveTheEnd(*player);
}

void ServerNetworkHandler::changePlayerDimension(ServerPlayer &player, DimensionType dimension,
                                                 const Vector3f &position) {
    changePlayerLevel(player, getWorldFor(player).getLevel(dimension), position);
}

bool ServerNetworkHandler::changePlayerLevel(ServerPlayer &player, Level &destinationLevel, const Vector3f &position,
                                             DimensionChangeCause cause, const Vector3f *rotation) {
    if (player.isIn(destinationLevel))
        return false;

    // a turned-off Nether or End takes nobody in
    if (!getWorldOf(destinationLevel).hasLevel(destinationLevel.getDimensionType()))
        return false;

    const DimensionType dimension = destinationLevel.getDimensionType();
    const bool sameDimension = player.getDimension() == dimension;
    const bool otherWorld = player.getWorldId() != destinationLevel.getWorldId();

    Vector3f destination = position;
    EventSignal<PlayerLevelChangeBeforeEvent> &changeDimension = mEventBus.before().mPlayerChangeDimension;
    if (!sameDimension && changeDimension.hasSubscribers()) {
        PlayerLevelChangeBeforeEvent event(player, destinationLevel, position);
        changeDimension.emit(event);
        if (event.isCancelled())
            return false;

        destination = event.mPosition;
    }

    EventSignal<PlayerLevelChangeBeforeEvent> &changeWorld = mEventBus.before().mPlayerChangeWorld;
    if (otherWorld && changeWorld.hasSubscribers()) {
        PlayerLevelChangeBeforeEvent event(player, destinationLevel, destination);
        changeWorld.emit(event);
        if (event.isCancelled())
            return false;

        destination = event.mPosition;
    }

    Level &previous = getLevelFor(player);
    World &previousWorld = getWorldFor(player);
    const Vector3f fromLocation = player.getPosition();

    // nobody rides from a dimension to another
    if (player.isRiding())
        RideSystem::dismount(*this, player, false);
    RideSystem::ejectAll(*this, player);
    previous.unregisterAllChunkLoaders(player.getRuntimeId());

    // an open window names a block or an actor of the world being left; a virtual container screen closes too
    player.getInventoryManager().onCurrentWindowRemove();
    player.getInventoryManager().closeVirtualContainer(VirtualContainerCloseReason::ServerClosed);

    // a spyglass or any other use held through the portal ends with the dimension change, as on the client
    stopItemUse(player);
    player.setWatchingEndCredits(false);
    BlockActionHandler::invalidateViewerBatch();
    player.moveToLevel(destinationLevel);
    // an awake player leaving the overworld can bring the remaining sleepers up to the threshold
    _updateSleepingPlayerList(previousWorld);
    if (sameDimension) {
        _clearWorldView(player);
    } else {
        // viewers of the old dimension cannot follow the player through the transition
        despawnPlayerForViewers(player);
        _clearVisibleActors(player);
        _clearPlayerVisiblePlayers(player);
        _invalidatePlayerVisibility(player);
        player.setAwaitingDimensionAck(true);
    }

    ChunkStreamState &stream = player.getChunkStreamState();
    ChunkStreamState nextStream;
    nextStream.mSendTick = stream.mSendTick;
    nextStream.mSendsThisTick = stream.mSendsThisTick;
    nextStream.mRadius = stream.mRadius;
    // the client keeps the seed from login; only the foreign chunks it received can be stale on return
    const uint32_t terrainOrigin = stream.mTerrainOriginWorld.value_or(previous.getWorldId());
    nextStream.mTerrainOriginWorld = terrainOrigin;
    if (sameDimension && otherWorld && destinationLevel.getWorldId() == terrainOrigin
        && getProperties().getClientSideChunkGenerationEnabled())
        nextStream.mTerrainRefresh = player.getSentChunks();

    const bool spawnReady = player.hasSpawnChunksReady();
    player.resetChunkStreaming();
    if (sameDimension)
        player.setSpawnChunksReady(spawnReady);
    BlockActionHandler::invalidateViewerBatch();
    stream = std::move(nextStream);

    player.setPosition(destination);
    if (rotation != nullptr)
        player.setRotation(*rotation);
    player.clearPendingMove();

    if (otherWorld)
        _sendWorldState(player);

    if (sameDimension) {
        // a real dimension transition may already be awaiting acknowledgement
        if (player.isAwaitingDimensionAck()) {
            ChunkStreamHandler::handleTeleport(*this, player);
        } else {
            player.teleport(*this, destination, MovePlayerTeleportationCause::Behavior);
            ItemActorHandler::sendItemActorsTo(*this, player);
        }
        return true;
    }

    _sendDimensionChange(player, dimension, destination);
    ChunkStreamHandler::handleTeleport(*this, player);
    mScriptEngine.onPlayerDimensionChange(player, previous, fromLocation, destinationLevel, destination, cause);
    return true;
}

void ServerNetworkHandler::_clearWorldView(ServerPlayer &player) {
    // without a dimension change the client still knows the entities from the previous world
    std::vector<int64_t> removed;
    const auto &visiblePlayers = player.getVisiblePlayers();
    const auto &visibleActors = player.getVisibleActors();
    removed.reserve(visiblePlayers.size() + visibleActors.size());
    for (const auto &entry: mPlayers) {
        if (visiblePlayers.contains(entry.second.getRuntimeId()))
            removed.push_back(entry.second.getUniqueId());
    }
    for (const uint64_t id: visibleActors) {
        if (const ServerActor *actor = getActorByRuntimeId(id))
            removed.push_back(actor->getUniqueId());
    }
    for (const auto &item: mItemEntities) {
        if (visibleActors.contains(item->getRuntimeId()))
            removed.push_back(item->getUniqueId());
    }

    _clearPlayerVisiblePlayers(player);
    _clearVisibleActors(player);
    _invalidatePlayerVisibility(player);
    despawnPlayerForViewers(player);

    RemoveActorPacket packet;
    for (const int64_t uniqueId: removed) {
        packet.mUniqueActorId = uniqueId;
        sendPacketTo(player.getNetworkIdentifier(), packet);
    }
}

void ServerNetworkHandler::_sendDimensionChange(ServerPlayer &player, DimensionType dimension,
                                                const Vector3f &position) {
    ChangeDimensionPacket change;
    change.mDimension = Dimension::toId(dimension);
    change.mPosition = position;
    change.mRespawn = false;
    // the client reports the loading screen of this change under this id
    ServerPlayer::JoinTraits &traits = player.getJoinTraits();
    change.mHasLoadingScreenId = true;
    change.mLoadingScreenId = ++traits.mNextLoadingScreenId;
    traits.mLoadingScreenId = change.mLoadingScreenId;
    if (traits.mPendingLoadingScreens < 255)
        traits.mPendingLoadingScreens++;
    sendPacketTo(player.getNetworkIdentifier(), change);

    // before the chunks: without it the client waits ten more seconds on its loading screen
    PlayerActionPacket ack;
    ack.mRuntimeActorId = (int64_t) player.getRuntimeId();
    ack.mAction = PlayerActionType::DimensionChangeSuccess;
    sendPacketTo(player.getNetworkIdentifier(), ack);
}

void ServerNetworkHandler::onPlayerDimensionChangeAck(ServerPlayer &player) {
    if (!player.isAwaitingDimensionAck())
        return;

    player.setAwaitingDimensionAck(false);
    player.teleport(*this, player.getPosition(), MovePlayerTeleportationCause::Behavior);
    ItemActorHandler::sendItemActorsTo(*this, player);
    // a respawn that changed dimension defers its spawn to the viewers until this ack
    for (auto &entry: mPlayers) {
        if (&entry.second != &player)
            spawnPlayerTo(entry.second, player);
    }
}

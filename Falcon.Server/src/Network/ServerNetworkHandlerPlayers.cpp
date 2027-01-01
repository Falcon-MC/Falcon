#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Inventory/PlayerInventory.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/AddPlayerPacket.h"
#include "Protocol/Packets/MobArmorEquipmentPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "World/Actor/Movement/MovementConstants.h"

#include <cmath>

namespace {
    using MovementPhysics::PLAYER_EYE_HEIGHT;

    // a viewer was in range at the last visibility pass: one chunk more covers the move since
    const int32_t VIEWER_CHUNKS = 6;
}

bool ServerNetworkHandler::canPlayerSeePlayer(ServerPlayer &viewer, const ServerPlayer &target) {
    if (&viewer == &target || !viewer.isSpawned() || !target.isSpawned())
        return false;

    if (viewer.hidesPlayer(target) || !viewer.sharesLevelWith(target))
        return false;

    const Vector3f position = target.getPosition();
    if (!ChunkStreamHandler::isInActorRange(viewer.getPosition(), position))
        return false;

    return getLevelFor(target).isChunkPopulated((int32_t) std::floor(position.x) >> 4,
                                                (int32_t) std::floor(position.z) >> 4);
}

void ServerNetworkHandler::_sendPlayerSpawn(ServerPlayer &viewer, ServerPlayer &target) {
    const PlayerInventory &inventory = target.getInventory();

    AddPlayerPacket add;
    add.mUuid = LoginHandler::playerListUuid(target);
    add.mUsername = target.getName();
    add.mRuntimeActorId = (int64_t) target.getRuntimeId();
    add.mPosition = target.getPosition();
    add.mMotion = target.getMotion();
    add.mRotation = target.getRotation();
    add.mHand = inventory.getItemInHand();
    add.mGameType = target.getGameType();
    add.mMetadata = _buildPlayerData(target);
    RideSystem::appendSeatData(*this, target, add.mMetadata);
    add.mProperties = target.getNetworkProperties();
    add.mAbilities = LoginHandler::buildAbilities(*this, target);
    add.mBuildPlatform = target.getBuildPlatform();
    mNetworkHandler->send(viewer.getNetworkIdentifier(), add, mCodecContext);

    MobArmorEquipmentPacket armor;
    InventoryHandler::fillArmorEquipment(*this, target, armor);
    mNetworkHandler->send(viewer.getNetworkIdentifier(), armor, mCodecContext);

    MobEquipmentPacket offhand;
    offhand.mRuntimeActorId = (int64_t) target.getRuntimeId();
    offhand.mItem = inventory.getOffhand();
    offhand.mInventorySlot = PlayerInventory::OFFHAND_NETWORK_SLOT;
    offhand.mHotbarSlot = PlayerInventory::OFFHAND_NETWORK_SLOT;
    offhand.mContainerId = PlayerInventory::CONTAINER_ID_OFFHAND;
    mNetworkHandler->send(viewer.getNetworkIdentifier(), offhand, mCodecContext);

    // a player lying dead is shown dead, and not standing where it fell
    if (target.isDead()) {
        ActorEventPacket death;
        death.mRuntimeActorId = (int64_t) target.getRuntimeId();
        death.mEventId = (uint8_t) EntityEventType::DeathAnimation;
        mNetworkHandler->send(viewer.getNetworkIdentifier(), death, mCodecContext);
    }
}

void ServerNetworkHandler::_sendPlayerRemove(ServerPlayer &viewer, const ServerPlayer &target) {
    RemoveActorPacket remove;
    remove.mUniqueActorId = target.getUniqueId();

    mNetworkHandler->send(viewer.getNetworkIdentifier(), remove, mCodecContext);
}

void ServerNetworkHandler::setPlayerVisibleTo(ServerPlayer &viewer, ServerPlayer &target, bool visible) {
    if (&viewer == &target)
        return;
    _invalidatePlayerVisibility(viewer);
    viewer.setPlayerHidden(target, !visible);
    if (visible)
        spawnPlayerTo(viewer, target);
    else
        despawnPlayerFrom(viewer, target, true);
}

void ServerNetworkHandler::spawnPlayerTo(ServerPlayer &viewer, ServerPlayer &target) {
    _invalidatePlayerVisibility(viewer);
    if (canPlayerSeePlayer(viewer, target) && viewer.getVisiblePlayers().insert(target.getRuntimeId()).second) {
        target.addViewer(&viewer);
        _sendPlayerSpawn(viewer, target);
    }
}

void ServerNetworkHandler::despawnPlayerFrom(ServerPlayer &viewer, const ServerPlayer &target, bool sendPacket) {
    _invalidatePlayerVisibility(viewer);
    if (viewer.getVisiblePlayers().erase(target.getRuntimeId()) != 0) {
        if (ServerPlayer *mutableTarget = getPlayerByRuntimeId(target.getRuntimeId()))
            mutableTarget->removeViewer(&viewer);
        if (viewer.isSpawned() && sendPacket)
            _sendPlayerRemove(viewer, target);
    }
}

void ServerNetworkHandler::_clearPlayerVisiblePlayers(ServerPlayer &player) {
    auto &visible = player.getVisiblePlayers();
    for (const uint64_t targetId: visible) {
        if (ServerPlayer *target = getPlayerByRuntimeId(targetId))
            target->removeViewer(&player);
    }
    visible.clear();
}

void ServerNetworkHandler::_rebuildPlayerViewers() {
    for (auto &entry: mPlayers)
        entry.second.clearViewers();
    for (auto &entry: mPlayers) {
        ServerPlayer &viewer = entry.second;
        for (const uint64_t targetId: viewer.getVisiblePlayers()) {
            if (ServerPlayer *target = getPlayerByRuntimeId(targetId))
                target->addViewer(&viewer);
        }
    }
    mPlayerViewersValid = true;
}

void ServerNetworkHandler::_invalidatePlayerVisibility(const ServerPlayer &viewer) {
    // flagged, not erased: a hook may hide or show a player while the pass walks the cache
    const auto found = mPlayerVisibility.find(viewer.getRuntimeId());
    if (found != mPlayerVisibility.end())
        found->second.mDirty = true;
}

void ServerNetworkHandler::updatePlayerVisibility() {
    static const int32_t RANGE_CHUNKS = 4;
    static std::vector<uint64_t> changed;
    static std::vector<uint64_t> removed;
    static std::vector<uint64_t> gone;
    changed.clear();
    removed.clear();

    // updated in place: no map or uuid copy per tick when nobody moved between chunks
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        const Vector3f position = player.getPosition();
        const int32_t x = (int32_t) std::floor(position.x) >> 4;
        const int32_t z = (int32_t) std::floor(position.z) >> 4;
        const bool spawned = player.isSpawned();
        const bool populated = spawned && getLevelFor(player).isChunkPopulated(x, z);
        const auto inserted = mPlayerVisibility.try_emplace(player.getRuntimeId());
        PlayerVisibilityState &state = inserted.first->second;
        const bool moved = inserted.second || state.mWorld != player.getWorldId()
                           || state.mDimension != player.getDimension() || state.mChunkX != x || state.mChunkZ != z
                           || state.mSpawned != spawned || state.mPopulated != populated
                           || state.mUuid != player.getUuid();
        if (moved) {
            changed.push_back(player.getRuntimeId());
            state.mWorld = player.getWorldId();
            state.mDimension = player.getDimension();
            state.mChunkX = x;
            state.mChunkZ = z;
            state.mSpawned = spawned;
            state.mPopulated = populated;
            state.mUuid = player.getUuid();
        }
        state.mPlayer = &player;
        const bool externalChange = state.mVisibleCount != player.getVisiblePlayers().size();
        if (externalChange)
            mPlayerViewersValid = false;
        state.mRefresh = moved || state.mDirty || externalChange;
        state.mDirty = false;
        state.mSeen = true;
    }
    for (auto it = mPlayerVisibility.begin(); it != mPlayerVisibility.end();) {
        if (it->second.mSeen) {
            it->second.mSeen = false;
            ++it;
            continue;
        }
        removed.push_back(it->first);
        it = mPlayerVisibility.erase(it);
    }

    if (!changed.empty() || !removed.empty())
        mPlayerIndexDirty = true;

    // a send callback can move or disconnect a target during the pass
    const bool live = mNetworkHandler != nullptr
                      && (mNetworkHandler->hasSendHook() || mNetworkHandler->hasOutboundFilter());
    static std::vector<const PlayerVisibilityState *> targets;
    targets.clear();
    if (!live) {
        for (const uint64_t id: changed)
            targets.push_back(&mPlayerVisibility.at(id));
    }

    for (auto &entry: mPlayerVisibility) {
        PlayerVisibilityState &state = entry.second;
        if (!state.mRefresh && changed.empty() && removed.empty())
            continue;
        ServerPlayer &viewer = *state.mPlayer;
        auto &visible = viewer.getVisiblePlayers();
        for (const uint64_t id: removed)
            visible.erase(id);

        const auto canSee = [&](const PlayerVisibilityState &target) {
            if (live)
                return canPlayerSeePlayer(viewer, *target.mPlayer);
            return state.mPlayer != target.mPlayer && state.mSpawned && target.mPopulated
                   && state.mWorld == target.mWorld && state.mDimension == target.mDimension
                   && ChunkStreamHandler::isInActorChunkRange(state.mChunkX, state.mChunkZ, target.mChunkX, target.mChunkZ)
                   && !viewer.hidesPlayer(*target.mPlayer);
        };
        const auto update = [&](const PlayerVisibilityState &target) {
            const uint64_t id = target.mPlayer->getRuntimeId();
            if (canSee(target)) {
                if (visible.insert(id).second) {
                    target.mPlayer->addViewer(&viewer);
                    _sendPlayerSpawn(viewer, *target.mPlayer);
                }
            } else if (visible.erase(id) != 0) {
                target.mPlayer->removeViewer(&viewer);
                if (viewer.isSpawned())
                    _sendPlayerRemove(viewer, *target.mPlayer);
            }
        };

        if (state.mRefresh) {
            gone.clear();
            for (const uint64_t id: visible) {
                const auto target = mPlayerVisibility.find(id);
                if (target == mPlayerVisibility.end() || !canSee(target->second))
                    gone.push_back(id);
            }
            for (const uint64_t id: gone) {
                visible.erase(id);
                const auto target = mPlayerVisibility.find(id);
                if (target != mPlayerVisibility.end()) {
                    target->second.mPlayer->removeViewer(&viewer);
                    if (viewer.isSpawned())
                        _sendPlayerRemove(viewer, *target->second.mPlayer);
                }
            }
            if (viewer.isSpawned()) {
                forEachPlayerAroundChunk(state.mChunkX, state.mChunkZ, RANGE_CHUNKS, [&](ServerPlayer &target) {
                    if (visible.count(target.getRuntimeId()) != 0)
                        return;
                    const auto found = mPlayerVisibility.find(target.getRuntimeId());
                    if (found != mPlayerVisibility.end())
                        update(found->second);
                    else
                        spawnPlayerTo(viewer, target);
                });
            }
        } else if (live) {
            for (const uint64_t id: changed)
                update(mPlayerVisibility.at(id));
        } else {
            for (const PlayerVisibilityState *target: targets)
                update(*target);
        }
        state.mVisibleCount = visible.size();
    }

    if (!mPlayerViewersValid)
        _rebuildPlayerViewers();
}

void ServerNetworkHandler::broadcastPlayerMove(ServerPlayer &player) {
    if (!player.hasMovedSinceBroadcast())
        return;

    player.markMoveBroadcast();

    const PredictedKnockback &predicted = player.getPredictedKnockback();
    const Vector3f feet = player.getShownPosition();
    MovePlayerPacket move;
    move.mRuntimeActorId = (int64_t) player.getRuntimeId();
    move.mPosition = Vector3f(feet.x, feet.y + PLAYER_EYE_HEIGHT, feet.z);
    move.mRotation = player.getRotation();
    move.mMode = MovePlayerMode::Normal;
    move.mOnGround = predicted.isActive() ? predicted.isOnGround() : player.isOnGround();
    // viewers follow the clock of the player's own inputs, the one of its pushes too; a predicted position runs
    // ahead of them
    const int64_t inputTick = player.getMovementInputs().lastProcessedTick();
    move.mTick = mProperties.getPredictedKnockback() || inputTick < 0 ? (int64_t) mCurrentTick : inputTick;

    sendToActorViewers(player, move, false);
}

void ServerNetworkHandler::sendToActorViewers(const Actor &actor, const Packet &packet, bool includeSelf) {
    const bool individualHooks = mNetworkHandler->hasSendHook();
    thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> recipients;
    recipients.clear();
    const auto deliver = [&](const ServerPlayer &viewer) {
        if (individualHooks)
            mNetworkHandler->send(viewer.getNetworkIdentifier(), packet, mCodecContext);
        else
            recipients.emplace_back(viewer.getNetworkIdentifier());
    };
    const auto consider = [&](ServerPlayer &viewer) {
        if (&viewer == &actor || !viewer.isSpawned() || !viewer.sharesLevelWith(actor))
            return;
        const auto &visible = actor.isPlayer() ? viewer.getVisiblePlayers() : viewer.getVisibleActors();
        if (visible.count(actor.getRuntimeId()) != 0)
            deliver(viewer);
    };
    if (actor.isPlayer()) {
        const auto &self = static_cast<const ServerPlayer &>(actor);
        // self outside the walk: a teleport this tick leaves the player bucketed at its old chunk
        if (includeSelf && self.isSpawned())
            deliver(self);
        if (mPlayerViewersValid) {
            for (const ServerPlayer *viewer: self.getViewers()) {
                if (viewer != nullptr && viewer->isSpawned() && viewer->sharesLevelWith(self))
                    deliver(*viewer);
            }
        } else {
            const Vector3f position = actor.getPosition();
            forEachPlayerAroundChunk((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4,
                                     VIEWER_CHUNKS, consider);
        }
    } else {
        // autonomous actors can remain visible outside the normal chunk range
        for (auto &entry: mPlayers)
            consider(entry.second);
    }
    if (!individualHooks)
        mNetworkHandler->sendToMany(recipients, packet, mCodecContext);
}

void ServerNetworkHandler::sendToPlayerViewers(const ServerPlayer &player, const Packet &packet, bool includeSelf) {
    thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
    viewers.clear();
    if (includeSelf && player.isSpawned())
        viewers.emplace_back(player.getNetworkIdentifier());

    if (mPlayerViewersValid) {
        for (const ServerPlayer *viewer: player.getViewers()) {
            if (viewer != nullptr && viewer->isSpawned() && viewer->sharesLevelWith(player))
                viewers.emplace_back(viewer->getNetworkIdentifier());
        }
    } else {
        const Vector3f position = player.getPosition();
        forEachPlayerAroundChunk((int32_t) std::floor(position.x) >> 4, (int32_t) std::floor(position.z) >> 4,
                                 VIEWER_CHUNKS, [&](ServerPlayer &viewer) {
            if (&viewer != &player && viewer.isSpawned() && viewer.getVisiblePlayers().count(player.getRuntimeId()) != 0)
                viewers.emplace_back(viewer.getNetworkIdentifier());
        });
    }
    mNetworkHandler->sendToMany(viewers, packet, mCodecContext);
}

void ServerNetworkHandler::despawnPlayerForViewers(ServerPlayer &player) {
    const uint64_t runtimeId = player.getRuntimeId();
    for (auto &entry: mPlayers) {
        ServerPlayer &viewer = entry.second;
        if (&viewer == &player || viewer.getVisiblePlayers().erase(runtimeId) == 0)
            continue;

        // a known departure only deletes this target; preserve any earlier untracked change
        const auto cached = mPlayerVisibility.find(viewer.getRuntimeId());
        if (cached != mPlayerVisibility.end() && cached->second.mVisibleCount == viewer.getVisiblePlayers().size() + 1)
            --cached->second.mVisibleCount;
        if (viewer.isSpawned())
            _sendPlayerRemove(viewer, player);
    }
    player.clearViewers();
}

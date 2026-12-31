#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "World/Actor/Misc/FallingBlock.h"
#include "World/Actor/Misc/PrimedTntActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Inventory/TemporaryContainer.h"
#include "World/Level/Block/RespawnAnchorBlock.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Text/StringUtil.h"
#include "World/Level/Level.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "Scripting/Content/CustomContentRegistry.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
    constexpr const char *RETURN_ITEMS = "FalconReturnItems";

    int64_t actorColumn(const Actor &actor) {
        const Vector3f &position = actor.getPosition();
        return ChunkStreamHandler::packChunk((int32_t) std::floor(position.x) >> 4,
                                             (int32_t) std::floor(position.z) >> 4);
    }

    bool savedActorColumn(const ServerActor &actor, const Level &level, int64_t &column) {
        if (!actor.shouldSave() || !actor.isIn(level))
            return false;

        column = actorColumn(actor);
        return true;
    }
}

Tag ServerNetworkHandler::_writePlayerData(const ServerPlayer &player) {
    const World &world = getWorldFor(player);
    Tag data = player.saveNbt(world.getName());
    data.putLong(PlayerDataProvider::TAG_LEVEL_SEED, world.getSeed());
    if (mProperties.getKeepItemCooldowns())
        player.saveItemCooldowns(data, mCurrentTick);
    // after a crash the open screen won't exist, but its inputs still belong to the player
    PlayerInventory inventory = player.getInventory();
    auto returned = TemporaryContainer::takeAll(inventory, TemporaryContainer::Scope::PlayerLeft);
    for (auto &item: TemporaryContainer::take(inventory, ContainerType::Trade))
        returned.push_back(std::move(item));
    if (!returned.empty()) {
        Tag items = Tag::ofList(Tag::Type::Compound);
        for (const auto &item: returned)
            items.addToList(ItemStackNbt::write(item));
        data.put(RETURN_ITEMS, std::move(items));
    }

    EventSignal<PlayerDataSaveBeforeEvent> &dataSave = mEventBus.before().mPlayerDataSave;
    if (dataSave.hasSubscribers()) {
        PlayerDataSaveBeforeEvent event(player, data);
        dataSave.emit(event);
    }
    if (!player.getXuid().empty())
        data.putString(PlayerDataProvider::TAG_OWNER_XUID, player.getXuid());
    return data;
}

void ServerNetworkHandler::_savePlayerData(const ServerPlayer &player, SaveTransaction &transaction) {
    // loaded in sendStartGame: before it the player is blank, and would overwrite its own save
    if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent)
        return;

    const Tag data = _writePlayerData(player);
    if (!mPlayerData.savePlayerData(player.getName(), player.getXuid(), data, &transaction))
        throw std::runtime_error("Could not save player: " + player.getName());
}

std::vector<ItemStack> ServerNetworkHandler::_loadPlayerData(ServerPlayer &player) {
    World &defaultWorld = mWorlds.getDefault();
    player.moveToLevel(defaultWorld.getOverworld());
    player.setPosition(defaultWorld.getOverworld().getSpawnPositionForPlayer());
    player.setOpLevel(resolveOpLevel(player));

    player.setUniqueId(allocateActorUniqueId());

    flushDepartedPlayer(player);
    Tag data;
    if (!mPlayerData.loadPlayerData(player.getName(), player.getXuid(), data)) {
        player.resetFallDistance();
        return {};
    }

    // player files outlive a reset of the world's id counter. the ender chest already uses the id during load
    if (data.contains("UniqueID")) {
        const int64_t savedId = data.getLong("UniqueID");
        if (savedId == 0 || savedId == -1
            || (savedId != player.getUniqueId()
                && (getEntity(savedId) != nullptr || getItemEntity(savedId) != nullptr))) {
            data.remove("UniqueID");
        } else if (((uint64_t) savedId >> 32) == getLevel().getWorldStartCount()) {
            mActorUniqueIdCounter = std::max(mActorUniqueIdCounter, (uint32_t) savedId);
        }
    }
    player.loadNbt(data, mCodecContext);
    if (mProperties.getKeepItemCooldowns())
        player.loadItemCooldowns(data, mCurrentTick);
    player.resetFallDistance();

    World *savedWorld = mWorlds.find(data.getString(ServerPlayer::TAG_LEVEL, std::string()));
    const bool hasSeed = data.contains(PlayerDataProvider::TAG_LEVEL_SEED);
    const bool replaced = savedWorld != nullptr && hasSeed
                          && data.getLong(PlayerDataProvider::TAG_LEVEL_SEED) != savedWorld->getSeed();
    if (replaced && player.getSpawnWorld() == savedWorld->getName())
        player.clearSpawnPoint();

    Level *savedLevel = savedWorld != nullptr && !replaced && savedWorld->hasLevel(player.getDimension())
                                ? &savedWorld->getLevel(player.getDimension())
                                : nullptr;
    // older saves lack a seed. recover only players buried at both feet and eyes
    if (savedLevel != nullptr && !hasSeed && !player.isSpectator() && player.getHealth() > 0.0f) {
        const Vector3f feet = player.getPosition();
        const Vector3f eyes = player.getEyePosition();
        if (std::abs(feet.x) <= 30000000.0f && std::abs(feet.z) <= 30000000.0f && feet.y >= savedLevel->getMinY()
            && eyes.y <= savedLevel->getMaxY()) {
            savedLevel->getChunk((int32_t) std::floor(feet.x) >> 4, (int32_t) std::floor(feet.z) >> 4);
            if (_isInWall(*savedLevel, feet) && _isInWall(*savedLevel, eyes))
                savedLevel = nullptr;
        }
    }
    if (savedLevel != nullptr) {
        player.moveToLevel(*savedLevel);
    } else {
        Level &spawn = (savedWorld == nullptr ? defaultWorld : *savedWorld).getOverworld();
        player.setDimension(DimensionType::Overworld);
        player.moveToLevel(spawn);
        player.setPosition(spawn.getSpawnPositionForPlayer());
        player.setMotion(Vector3f());
    }

    if (player.getHealth() <= 0.0f) {
        Level *destination = nullptr;
        std::optional<Vector3i> anchor;
        const Vector3f spawn = _respawnPositionFor(player, destination, anchor);
        if (anchor.has_value())
            RespawnAnchorBlock::addCharge(*this, *destination, *anchor, -1);

        player.setDead(false);
        player.resetHunger();
        player.resetAirSupply();
        player.setHealth(player.getMaxHealth());
        player.moveToLevel(*destination);
        player.setPosition(spawn);
        player.setMotion(Vector3f());
        player.resetFallDistance();
    }

    std::vector<ItemStack> overflow;
    const Tag *items = data.get(RETURN_ITEMS);
    if (items != nullptr && items->getType() == Tag::Type::List) {
        std::vector<int> touched;
        for (const Tag &entry: items->getList()) {
            ItemStack item = ItemStackNbt::read(entry, mCodecContext);
            if (item.isAir())
                continue;
            item.mCount = player.getInventory().addItemPartial(item, touched);
            if (item.mCount > 0)
                overflow.push_back(std::move(item));
        }
    }
    return overflow;
}

void ServerNetworkHandler::loadActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ) {
    spawnStoredActors(level, level.loadEntities(chunkX, chunkZ));
}

void ServerNetworkHandler::spawnStoredActors(Level &level, const std::vector<Tag> &entities) {
    std::unordered_set<int64_t> itemIds;
    size_t consecutiveItems = 0;
    for (const Tag &tag: entities) {
        const std::string identifier = tag.getString("identifier", std::string());
        if (identifier.empty())
            continue;

        if (identifier == ItemActor::IDENTIFIER) {
            // callbacks can change the list between restores
            constexpr size_t indexAfter = 32;
            if (!mNetworkHandler || mNetworkHandler->hasSendHook() || mNetworkHandler->hasOutboundFilter()
                || mScriptEngine.hasSubscribers("after.entitySpawn") || mScriptEngine.hasSubscribers("after.entityLoad"))
                consecutiveItems = 0;
            else if (++consecutiveItems == indexAfter) {
                itemIds.clear();
                itemIds.reserve(mItemEntities.size());
                for (const auto &item: mItemEntities)
                    itemIds.insert(item->getUniqueId());
            }
            ItemActorHandler::restoreItem(*this, level, tag, consecutiveItems >= indexAfter ? &itemIds : nullptr);
            continue;
        }
        consecutiveItems = 0;

        const auto loaded = tag.contains("UniqueID") ? mActors.find(tag.getLong("UniqueID")) : mActors.end();
        if (loaded != mActors.end() && loaded->second->isIn(level))
            continue;

        // unique ids are unique only per world database: a clashing actor from another world gets a fresh id;
        // generated mobs have none yet: chunk workers can't allocate one
        const bool idTaken = loaded != mActors.end() || !tag.contains("UniqueID");

        const uint64_t runtimeId = allocateRuntimeId();

        std::unique_ptr<ServerActor> actor;
        if (identifier == FallingBlock::IDENTIFIER)
            actor.reset(new FallingBlock(runtimeId, BlockState()));
        else if (identifier == PrimedTntActor::IDENTIFIER)
            actor.reset(new PrimedTntActor(runtimeId, PrimedTntActor::DEFAULT_FUSE));
        else
            actor = ActorClassRegistry::create(runtimeId, identifier);

        actor->getAttributes() = ActorAttributes::createActorDefaults();

        MobActor *mob = dynamic_cast<MobActor *>(actor.get());
        if (mob != nullptr)
            mob->setMaxHealth(mob->resolveMaxHealth(mProperties.getDifficulty()));

        const CustomActorDefinition *definition = CustomContentRegistry::getInstance().getActorDefinition(identifier);
        if (definition != nullptr) {
            actor->setDefinition(definition);
            actor->setProjectile(definition->mIsProjectile);
        }

        actor->loadNbt(tag);
        if (mob != nullptr && mProperties.getDifficulty() == Difficulty::Peaceful && mob->shouldRemoveInPeaceful()) {
            level.eraseEntity(actor->getUniqueId());
            continue;
        }

        if (idTaken)
            actor->setUniqueId(allocateActorUniqueId());
        actor->initializeProperties();
        if (mob != nullptr)
            mob->getEquipment().loadNbt(tag, mCodecContext);
        else
            actor->loadEquipment(tag, mCodecContext);
        actor->moveToLevel(level);

        ServerActor *result = _registerActor(std::move(actor));

        broadcastActorSpawn(*result);
        if (MobActor *loaded = dynamic_cast<MobActor *>(result))
            loaded->upgradeDefinition(*this, true);
        mScriptEngine.onEntitySpawn(*result, "Loaded");
        mScriptEngine.onEntityLoad(*result);
    }

    _resolvePendingRides();
}

void ServerNetworkHandler::loadBlockActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ) {
    level.getBlockActors().loadChunk(chunkX, chunkZ, level.loadBlockEntities(chunkX, chunkZ), mCodecContext);
}

bool ServerNetworkHandler::saveBlockActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ, bool cull) {
    if (!level.saveBlockEntities(chunkX, chunkZ, level.getBlockActors().saveChunk(chunkX, chunkZ)))
        return false;

    if (cull)
        level.getBlockActors().unloadChunk(chunkX, chunkZ);
    return true;
}

bool ServerNetworkHandler::saveActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ, bool cull) {
    std::vector<Tag> entities;
    std::vector<int64_t> culled;

    const int64_t target = ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
    for (auto &entry: mActors) {
        ServerActor &actor = *entry.second;
        int64_t column = 0;
        if (!savedActorColumn(actor, level, column) || column != target)
            continue;

        entities.push_back(actor.saveNbt());
        if (cull)
            culled.push_back(entry.first);
    }

    const size_t actorCount = entities.size();
    ItemActorHandler::saveItemsInChunk(*this, level, chunkX, chunkZ, entities);
    if (!cull)
        return level.saveEntities(chunkX, chunkZ, entities);

    if (!level.beginStorageBatch())
        return false;
    try {
        if (!level.saveEntities(chunkX, chunkZ, entities)
            || !saveBlockActorsForChunk(level, chunkX, chunkZ, false)
            || !level.commitStorageBatch()) {
            level.discardStorageBatch();
            return false;
        }
    } catch (...) {
        level.discardStorageBatch();
        throw;
    }

    // the save and unload passes use the same item predicate
    if (entities.size() != actorCount)
        ItemActorHandler::unloadItemsInChunk(*this, level, chunkX, chunkZ);
    level.getBlockActors().unloadChunk(chunkX, chunkZ);
    for (const int64_t uniqueId: culled)
        _unregisterActor(uniqueId);
    return true;
}

bool ServerNetworkHandler::unloadActorColumns(Level &level, const std::vector<int64_t> &columns) {
    struct LeavingColumn {
        std::vector<Tag> mEntities;
        std::vector<int64_t> mActors;
        bool mHasItems = false;
    };
    std::unordered_map<int64_t, LeavingColumn> leaving;
    leaving.reserve(columns.size());
    for (const int64_t column: columns)
        leaving.try_emplace(column);

    for (auto &entry: mActors) {
        ServerActor &actor = *entry.second;
        int64_t column = 0;
        if (!savedActorColumn(actor, level, column))
            continue;
        const auto found = leaving.find(column);
        if (found == leaving.end())
            continue;
        found->second.mEntities.push_back(actor.saveNbt());
        found->second.mActors.push_back(entry.first);
    }

    // a slowed down database holds every write for a millisecond: one for all the columns, not one each
    if (!level.beginStorageBatch())
        return false;
    try {
        bool saved = true;
        for (auto &[column, content]: leaving) {
            const int32_t chunkX = (int32_t) (column >> 32);
            const int32_t chunkZ = (int32_t) (column & 0xffffffff);
            const size_t actorCount = content.mEntities.size();
            ItemActorHandler::saveItemsInChunk(*this, level, chunkX, chunkZ, content.mEntities);
            content.mHasItems = content.mEntities.size() != actorCount;
            saved = level.saveEntities(chunkX, chunkZ, content.mEntities)
                    && saveBlockActorsForChunk(level, chunkX, chunkZ, false);
            if (!saved)
                break;
        }
        if (!saved || !level.commitStorageBatch()) {
            level.discardStorageBatch();
            return false;
        }
    } catch (...) {
        level.discardStorageBatch();
        throw;
    }

    for (const int64_t column: columns) {
        const int32_t chunkX = (int32_t) (column >> 32);
        const int32_t chunkZ = (int32_t) (column & 0xffffffff);
        const LeavingColumn &content = leaving.at(column);
        if (content.mHasItems)
            ItemActorHandler::unloadItemsInChunk(*this, level, chunkX, chunkZ);
        level.getBlockActors().unloadChunk(chunkX, chunkZ);
        for (const int64_t uniqueId: content.mActors)
            _unregisterActor(uniqueId);
    }
    return true;
}

bool ServerNetworkHandler::saveAllActors(SaveTransaction *transaction) {
    bool saved = true;
    for (Level *level: getLevels()) {
        if (!level->isStorageOpen())
            continue;
        PistonSystem::finishMoves(*this, *level);
        const std::unordered_set<int64_t> &columns = getWorldOf(*level).getActorLoadedChunks(level->getDimensionType());

        // keep item NBT live for only one column, after the regular actors as in saveActorsForChunk
        struct SavedColumn {
            std::vector<Tag> mActors;
            std::vector<const ItemActor *> mItems;
        };
        std::unordered_map<int64_t, SavedColumn> byChunk;
        for (auto &entry: mActors) {
            ServerActor &actor = *entry.second;
            int64_t column = 0;
            if (savedActorColumn(actor, *level, column) && columns.count(column) != 0)
                byChunk[column].mActors.push_back(actor.saveNbt());
        }
        if (!columns.empty()) {
            for (const auto &item: mItemEntities) {
                if (item->isRemoved() || !item->isIn(*level))
                    continue;
                const int64_t column = actorColumn(*item);
                if (columns.contains(column))
                    byChunk[column].mItems.push_back(item.get());
            }
        }

        // two writes per loaded column, thousands with many players: a write slowdown sleeps a millisecond on each
        if (!level->beginStorageBatch())
            return false;
        try {
            for (const int64_t column: columns) {
                const int32_t chunkX = (int32_t) (column >> 32);
                const int32_t chunkZ = (int32_t) (column & 0xffffffff);

                std::vector<Tag> entities;
                const auto found = byChunk.find(column);
                if (found != byChunk.end()) {
                    entities = std::move(found->second.mActors);
                    entities.reserve(entities.size() + found->second.mItems.size());
                    for (const ItemActor *item: found->second.mItems)
                        entities.push_back(item->saveNbt());
                }
                if (!level->saveEntities(chunkX, chunkZ, entities)
                    || !saveBlockActorsForChunk(*level, chunkX, chunkZ, false))
                    saved = false;
            }
            if (transaction != nullptr) {
                const auto saveTouched = [&](const std::vector<std::pair<const Level *, int64_t>> &touched) {
                    for (const auto &[source, column]: touched) {
                        if (source != level || columns.contains(column))
                            continue;
                        const int32_t x = (int32_t) (column >> 32);
                        const int32_t z = (int32_t) column;
                        if (level->getBlockActors().isChunkLoaded(x, z)
                            && !saveBlockActorsForChunk(*level, x, z, false))
                            saved = false;
                    }
                };
                for (auto &entry: mPlayers)
                    saveTouched(entry.second.getInventoryManager().getTouchedColumns());
                for (const DepartedPlayer &departed: mState->mDepartedPlayers)
                    saveTouched(departed.mTouchedColumns);
                if (level == &getLevel())
                    saveWorldDynamicProperties(true);
            }
            if (!saveStrayActors(*level, columns))
                saved = false;
            if (!saved) {
                level->discardStorageBatch();
                return false;
            }
            if (!level->commitStorageBatch(transaction))
                return false;
        } catch (...) {
            level->discardStorageBatch();
            throw;
        }
    }
    return saved;
}

// one walked out of the loaded columns keeps ticking: the column it left is written without it
bool ServerNetworkHandler::saveStrayActors(Level &level, const std::unordered_set<int64_t> &loadedColumns) {
    std::unordered_map<int64_t, std::vector<Tag>> byChunk;
    for (auto &entry: mActors) {
        int64_t column = 0;
        if (savedActorColumn(*entry.second, level, column) && loadedColumns.count(column) == 0)
            byChunk[column].push_back(entry.second->saveNbt());
    }

    for (const std::unique_ptr<ItemActor> &item: mItemEntities) {
        if (item->isRemoved() || !item->isIn(level))
            continue;

        const int64_t column = actorColumn(*item);
        if (loadedColumns.count(column) == 0)
            byChunk[column].push_back(item->saveNbt());
    }

    bool saved = true;
    for (const auto &entry: byChunk) {
        if (!level.appendEntities((int32_t) (entry.first >> 32), (int32_t) (entry.first & 0xffffffff), entry.second))
            saved = false;
    }
    return saved;
}

bool ServerNetworkHandler::_isStorageWriteStalled() {
    for (Level *level: getLevels()) {
        if (level->isStorageWriteStalled())
            return true;
    }
    return false;
}

SaveJournal &ServerNetworkHandler::getSaveJournal() {
    return mState->mSaveJournal;
}

void ServerNetworkHandler::_notifyWorldSave(World *only) {
    if (mState->mSavingCheckpoint || mState->mNotifyingWorldSave)
        throw std::runtime_error("A save is already being collected");

    EventSignal<WorldSaveAfterEvent> &signal = mEventBus.after().mWorldSave;
    if (!signal.hasSubscribers())
        return;

    mState->mNotifyingWorldSave = true;
    struct Reset {
        bool &mNotifying;
        ~Reset() { mNotifying = false; }
    } reset{mState->mNotifyingWorldSave};

    const auto notify = [&](World &world) {
        if (world.getOverworld().isStorageOpen()) {
            WorldSaveAfterEvent event(world);
            signal.emit(event);
        }
    };
    if (only != nullptr) {
        notify(*only);
        return;
    }

    std::vector<uint32_t> worlds;
    for (const World *world: mWorlds.getWorlds())
        worlds.push_back(world->getId());
    for (const uint32_t id: worlds) {
        if (World *world = mWorlds.find(id))
            notify(*world);
    }
}

void ServerNetworkHandler::saveCheckpoint(SaveTransaction transaction, bool wait) {
    _notifyWorldSave();
    _saveCheckpoint(std::move(transaction), wait);
}

void ServerNetworkHandler::_saveCheckpoint(SaveTransaction transaction, bool wait) {
    if (mState->mSavingCheckpoint || mState->mNotifyingWorldSave)
        throw std::runtime_error("A save is already being collected");
    mState->mSavingCheckpoint = true;
    struct Reset {
        bool &mSaving;
        ~Reset() {
            mSaving = false;
        }
    } reset{mState->mSavingCheckpoint};

    getSaveJournal().finish();
    for (auto &entry: mPlayers) {
        const ServerPlayer &player = entry.second;
        // a plugin can save while a player leaves: its ender chest is gone by then, the data taken before counts
        if (!player.getName().empty() && !player.isSimulated() && !_hasDepartedSave(player))
            _savePlayerData(player, transaction);
    }
    for (const DepartedPlayer &departed: mState->mDepartedPlayers) {
        if (!mPlayerData.savePlayerData(departed.mName, departed.mXuid, departed.mData, &transaction))
            throw std::runtime_error("Could not save player: " + departed.mName);
    }
    if (!saveAllActors(&transaction))
        throw std::runtime_error("Could not save world entities");

    getSaveJournal().commit(std::move(transaction), wait, mProperties.getSaveJournal());
    mState->mDepartedPlayers.clear();
    for (auto &entry: mPlayers)
        entry.second.getInventoryManager().clearTouchedColumns();
}

void ServerNetworkHandler::_queueDepartedPlayer(const ServerPlayer &player) {
    mState->mDepartedPlayers.push_back({player.getName(), player.getXuid(), _writePlayerData(player),
                                        player.getInventoryManager().getTouchedColumns()});
    mState->mDepartedSaveDue = true;
}

// a checkpoint holds every player and the loaded world: the players leaving while one is written share the next
void ServerNetworkHandler::_saveDepartedPlayers() {
    if (!mState->mDepartedSaveDue || getSaveJournal().isWriting())
        return;

    // after a failure the players stay for the next checkpoint: retried at the next leave, not every tick
    mState->mDepartedSaveDue = false;
    try {
        saveCheckpoint({}, false);
    } catch (const std::exception &exception) {
        LOG_ERROR(LogAreaID::Server, "Could not save the players who left: %s", exception.what());
    }
}

bool ServerNetworkHandler::_hasDepartedSave(const ServerPlayer &player) const {
    const std::vector<DepartedPlayer> &players = mState->mDepartedPlayers;
    if (players.empty())
        return false;
    const std::string name = StringUtil::toLowerCase(player.getName());
    return std::any_of(players.begin(), players.end(), [&](const DepartedPlayer &departed) {
        return departed.mXuid == player.getXuid()
               && (!departed.mXuid.empty() || StringUtil::toLowerCase(departed.mName) == name);
    });
}

void ServerNetworkHandler::flushDepartedPlayer(const ServerPlayer &player) {
    if (_hasDepartedSave(player))
        saveCheckpoint({}, false);
}

bool ServerNetworkHandler::_unloadNeedsCheckpoint(const Level &level,
                                                  const std::unordered_set<int64_t> &columns) const {
    if ((mPlayers.empty() && mState->mDepartedPlayers.empty()) || columns.empty())
        return false;

    // one inventory can link several columns, including a double chest across a border
    const auto unloads = [&](const std::vector<std::pair<const Level *, int64_t>> &touched) {
        return std::any_of(touched.begin(), touched.end(), [&](const auto &place) {
            return place.first == &level && columns.contains(place.second);
        });
    };
    if (std::any_of(mPlayers.begin(), mPlayers.end(), [&](const auto &entry) {
            return unloads(entry.second.getInventoryManager().getTouchedColumns());
        })
        || std::any_of(mState->mDepartedPlayers.begin(), mState->mDepartedPlayers.end(),
                       [&](const DepartedPlayer &departed) { return unloads(departed.mTouchedColumns); }))
        return true;
    return std::any_of(mItemEntities.begin(), mItemEntities.end(), [&](const auto &item) {
        return !item->isRemoved() && item->isIn(level) && columns.contains(actorColumn(*item));
    });
}

void ServerNetworkHandler::_checkpointBeforeUnload(Level &level, const std::unordered_set<int64_t> &columns) {
    if (!_unloadNeedsCheckpoint(level, columns))
        return;

    saveCheckpoint({}, false);
    // from there the journal, when it is on, holds the players: their files need not be written for the columns to go
    getSaveJournal().finishWorlds();
}

void ServerNetworkHandler::autoSave(bool wait) {
    if (!getLevel().isStorageOpen())
        return;

    _notifyWorldSave();
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::vector<std::pair<Level *, uint64_t>> failures;
    if (wait) {
        for (Level *level: getLevels())
            failures.emplace_back(level, level->getSaveFailureCount());
    }

    _saveCheckpoint({}, wait);
    saveScoreboard(wait);
    mScriptEngine.saveWorldClocks();

    for (World *world: mWorlds.getWorlds())
        world->saveAll(wait);
    for (const auto &entry: failures) {
        if (entry.first->getSaveFailureCount() != entry.second)
            throw std::runtime_error("Could not save level: " + entry.first->getName());
    }

    const long long elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    LOG_INFO(LogAreaID::Server, "%s the world save in %lld ms", wait ? "Completed" : "Queued", elapsed);
}

bool ServerNetworkHandler::_loadActiveColumnActors(Level &level, std::unordered_set<int64_t> &loaded, int64_t column) {
    if (loaded.count(column) != 0)
        return true;

    const int32_t chunkX = (int32_t) (column >> 32);
    const int32_t chunkZ = (int32_t) (column & 0xffffffff);
    if (!level.isChunkResident(chunkX, chunkZ))
        return false;

    loadActorsForChunk(level, chunkX, chunkZ);
    loadBlockActorsForChunk(level, chunkX, chunkZ);
    loaded.insert(column);
    return true;
}

bool ServerNetworkHandler::syncActorPersistence(Level &level, const std::vector<int64_t> &activeColumns) {
    if (!level.isStorageOpen())
        return false;

    std::unordered_set<int64_t> &loadedChunks = getWorldOf(level).getActorLoadedChunks(level.getDimensionType());
    // the level holds the same columns as a set by now: no second copy to probe
    const std::unordered_set<int64_t> &active = level.getActiveColumns();
    bool deferred = false;

    for (const int64_t column: activeColumns) {
        if (!_loadActiveColumnActors(level, loadedChunks, column))
            deferred = true;
    }

    std::vector<int64_t> unloaded;
    for (const int64_t column: loadedChunks) {
        if (active.count(column) == 0)
            unloaded.push_back(column);
    }
    mState->mDeferredUnloads.erase(&level);
    if (!unloaded.empty()) {
        const std::unordered_set<int64_t> leaving(unloaded.begin(), unloaded.end());
        // saving them would hold the tick until the worlds are written, and a second checkpoint until all of the
        // first is: the columns go on a later tick
        if (getSaveJournal().isWritingWorlds()
            || (getSaveJournal().isWriting() && _unloadNeedsCheckpoint(level, leaving))) {
            mState->mDeferredUnloads.insert(&level);
            return true;
        }
        PistonSystem::finishMoves(*this, level, &leaving);
        _checkpointBeforeUnload(level, leaving);
    }

    if (!unloaded.empty() && unloadActorColumns(level, unloaded)) {
        for (const int64_t column: unloaded)
            loadedChunks.erase(column);
    } else {
        // one that cannot be written keeps only itself loaded
        for (const int64_t column: unloaded) {
            const int32_t chunkX = (int32_t) (column >> 32);
            const int32_t chunkZ = (int32_t) (column & 0xffffffff);
            if (saveActorsForChunk(level, chunkX, chunkZ, true))
                loadedChunks.erase(column);
        }
    }
    if (!unloaded.empty())
        saveStrayActors(level, loadedChunks);

    return deferred;
}

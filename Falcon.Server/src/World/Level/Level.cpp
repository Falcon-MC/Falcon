#include "World/Level/Level.h"
#include "World/Level/Storage/SaveJournal.h"

#include "World/Actor/Component/ActorOwnerComponent.h"
#include "World/Actor/Component/ActorRegistryLifetime.h"
#include "World/Actor/Component/DimensionTypeComponent.h"
#include "World/Level/Biome/BiomeRegistry.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/LevelGen/GeneratorRegistry.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"
#include "World/Level/LevelGen/Overworld/Biome/ClimateAttributes.h"
#include "World/Level/Particle/Particle.h"
#include "World/Level/LightSystem.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"

#include "World/Level/Block/Actor/DataDrivenBlockActor.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/ThreadName.h"
#include "Server/WorldGenMetrics.h"
#include "Server/PropertiesSettings.h"
#include "Core/Threading/LiveSet.h"
#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Chunk/ChunkWorkerLimits.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/World.h"

#include <entt/entity/registry.hpp>

#include <array>
#include <atomic>
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <random>
#include <stdexcept>
#include <utility>

#if defined(__linux__) && defined(__GLIBC__)
#include <malloc.h>
#include <system_error>
#include <thread>
#elif defined(__APPLE__)
#include <malloc/malloc.h>
#endif

namespace {
#if defined(__linux__) && defined(__GLIBC__)
    class HeapTrimWorker {
    public:
        ~HeapTrimWorker() {
            mState.store(State::Stopping);
            mState.notify_one();
            mThread.join();
        }

        void request() {
            State idle = State::Idle;
            if (mState.compare_exchange_strong(idle, State::Requested))
                mState.notify_one();
        }

    private:
        enum class State { Idle, Requested, Stopping };

        void run() {
            falcon::setCurrentThreadName("Falcon-HeapTrim");
            for (;;) {
                mState.wait(State::Idle);
                if (mState.load() == State::Stopping)
                    return;

                // keep the request set until trimming ends: all levels share the same allocator
                malloc_trim(0);
                State requested = State::Requested;
                if (!mState.compare_exchange_strong(requested, State::Idle))
                    return;
            }
        }

        std::atomic<State> mState{State::Idle};
        std::thread mThread{[this] { run(); }};
    };
#endif

    // rises whenever a chunk leaves a level: a remembered chunk is good only for the epoch it was found in
    std::atomic<uint64_t> gChunkEpoch{1};

    // a range for each level: one built at the address of another must not repeat its revisions
    uint64_t firstBlockRevision() {
        static std::atomic<uint64_t> levels{0};
        return levels.fetch_add(1, std::memory_order_relaxed) << 32;
    }

    // a view source walks its bounds in rows of x when it does not shuffle
    bool inViewOrder(int64_t left, int64_t right) {
        const int32_t leftZ = (int32_t) (left & 0xffffffff);
        const int32_t rightZ = (int32_t) (right & 0xffffffff);
        if (leftZ != rightZ)
            return leftZ < rightZ;
        return (int32_t) (left >> 32) < (int32_t) (right >> 32);
    }

    // player ticks, redstone and visibility revisit the same chunks in separate passes
    struct ChunkMemo {
        const Level *mLevel = nullptr;
        int64_t mKey = 0;
        LevelChunk *mChunk = nullptr;
        uint64_t mEpoch = 0;
    };
    ChunkMemo &chunkMemo(int64_t key) {
        static constexpr size_t buckets = 2048;
        thread_local std::array<ChunkMemo, buckets> entries;
        const uint64_t mixed = (uint64_t) key * UINT64_C(0x9e3779b97f4a7c15);
        return entries[mixed >> (64 - std::countr_zero(buckets))];
    }

    // a level without a server (tools, tests) tells no one
    void emitChunkEvent(Level &level, EventSignal<ChunkAfterEvent> LevelAfterSignals::*which, int32_t chunkX,
                        int32_t chunkZ, bool generated) {
        ServerNetworkHandler *owner = level.getOwner();
        if (owner == nullptr)
            return;

        EventSignal<ChunkAfterEvent> &signal = owner->getEventBus().after().*which;
        if (!signal.hasSubscribers())
            return;

        ChunkAfterEvent event(level, chunkX, chunkZ, generated);
        signal.emit(event);
    }
}

namespace {
    const float HUMID_DOWNFALL = 0.85f;

    // level.dat "experiments": a byte per toggle name beside two bookkeeping flags
    std::vector<std::string> readExperiments(const Tag &levelDat) {
        std::vector<std::string> names;
        const Tag *experiments = levelDat.get("experiments");
        if (experiments == nullptr || !experiments->isCompound())
            return names;
        const std::vector<std::string> &keys = experiments->getKeys();
        const std::vector<Tag> &values = experiments->getValues();
        for (size_t index = 0; index < keys.size() && index < values.size(); ++index) {
            if (keys[index] == "experiments_ever_used" || keys[index] == "saved_with_toggled_experiments")
                continue;
            if (values[index].getType() == Tag::Type::Byte && values[index].asByte() != 0)
                names.push_back(keys[index]);
        }
        return names;
    }
}

bool Level::hasExperiment(const std::string &name) const {
    return std::find(mExperiments.begin(), mExperiments.end(), name) != mExperiments.end();
}

namespace {
    // never freed: a level owned by a static can outlive any static set
    LiveSet<Level> &liveLevels() {
        static auto *levels = new LiveSet<Level>();
        return *levels;
    }
}

bool Level::exists(const Level *level) {
    return liveLevels().contains(level);
}

Level::Level(const std::string &name, int viewDistance, int64_t seed, DimensionType dimension)
        : Level(name, viewDistance, seed, dimension, createActorRegistry(), nullptr) {}

Level::Level(const std::string &name, int viewDistance, int64_t seed, DimensionType dimension,
             entt::registry &actorRegistry)
        : Level(name, viewDistance, seed, dimension, nullptr, &actorRegistry) {}

Level::Level(const std::string &name, int viewDistance, int64_t seed, DimensionType dimension,
             std::unique_ptr<entt::registry> ownedActorRegistry, entt::registry *actorRegistry)
        : mName(name), mViewDistance(viewDistance), mSeed(seed), mDimension(dimension),
          mGenerator(DimensionFactory::createGenerator(dimension, seed)), mLiquidPhysics(*this),
          mOwnedActorRegistry(std::move(ownedActorRegistry)),
          mActorRegistry(actorRegistry != nullptr ? actorRegistry : mOwnedActorRegistry.get()) {
    mBlockRevision = firstBlockRevision();
    liveLevels().add(this);
}

Level::~Level() {
    liveLevels().remove(this);
    if (mOwnedActorRegistry != nullptr)
        closeActorRegistry(*mOwnedActorRegistry);
    else
        _detachActors();
    RedstoneSystem::forgetLevel(*this);
}

std::unique_ptr<entt::registry> Level::createActorRegistry() {
    auto registry = std::make_unique<entt::registry>();
    registry->ctx().emplace<std::shared_ptr<ActorRegistryLifetime>>(std::make_shared<ActorRegistryLifetime>());
    return registry;
}

void Level::closeActorRegistry(entt::registry &registry) {
    registry.ctx().get<std::shared_ptr<ActorRegistryLifetime>>().reset();
    _detachActors(registry, nullptr);
}

void Level::_detachActors(entt::registry &registry, const DimensionType *dimension) {
    std::vector<Actor *> leaving;
    const auto actors = std::as_const(registry).view<const ActorOwnerComponent, const DimensionTypeComponent>();
    for (const auto [entity, owner, type]: actors.each()) {
        if (dimension == nullptr || type.mDimensionType == *dimension)
            leaving.push_back(owner.mActor);
    }
    for (Actor *actor: leaving)
        actor->_leaveWorld();
}

void Level::_detachActors() {
    _detachActors(*mActorRegistry, mOwnedActorRegistry != nullptr ? nullptr : &mDimension);
}

void Level::decorate(LevelChunk &chunk, std::vector<GeneratedBlockChange> *overflow) {
    mGenerator->placeStructures(*this, chunk, overflow);
    mGenerator->decorate(*this, chunk, overflow);
}

Level &Level::operator=(Level &&other) noexcept {
    if (this == &other)
        return *this;

    const DimensionType previousDimension = mDimension;
    RedstoneSystem::moveLevelState(other, *this);

    _finishPendingChangeWrite(true);
    other._finishPendingChangeWrite(true);
    if (mChunkWorker != nullptr)
        mChunkWorker->stop();
    mChunkWorker.reset();

    if (other.mChunkWorker != nullptr)
        other.mChunkWorker->stop();
    other.mChunkWorker.reset();

    mName = std::move(other.mName);
    mViewDistance = other.mViewDistance;
    mTime = other.mTime;
    mWorldTick = other.mWorldTick;
    mBlockRevision = firstBlockRevision();
    mSeed = other.mSeed;
    mDimension = other.mDimension;
    mWorldId = other.mWorldId;
    mSpawnPosition = other.mSpawnPosition;
    mHasSpawnPosition = other.mHasSpawnPosition;
    mDefaultSpawnPosition = other.mDefaultSpawnPosition;
    mHasDefaultSpawnPosition = other.mHasDefaultSpawnPosition;
    mGenerator = std::move(other.mGenerator);
    mGeneratorName = std::move(other.mGeneratorName);
    mTerrainCache = other.mTerrainCache;
    mStorage = std::move(other.mStorage);
    mChunks = std::move(other.mChunks);
    gChunkEpoch.fetch_add(1, std::memory_order_relaxed);
    mPendingChunks = std::move(other.mPendingChunks);
    mPopulatingEdits = std::move(other.mPopulatingEdits);
    mActiveColumns = std::move(other.mActiveColumns);
    mActiveColumnOrder = std::move(other.mActiveColumnOrder);
    mActiveChunkOrder = std::move(other.mActiveChunkOrder);
    mNewlyResidentActiveColumns = std::move(other.mNewlyResidentActiveColumns);
    mCompletedChunks = std::move(other.mCompletedChunks);
    mDeferredSaves = std::move(other.mDeferredSaves);
    mIdleSaves = std::move(other.mIdleSaves);
    mWaitingEntities = std::move(other.mWaitingEntities);
    mQueuedEntityErasures = std::move(other.mQueuedEntityErasures);
    mErasingEntityBatch = std::move(other.mErasingEntityBatch);
    mErasingEntities = std::move(other.mErasingEntities);
    mEntityEraseWrite = std::move(other.mEntityEraseWrite);
    mRepopulatedChunks = std::move(other.mRepopulatedChunks);
    mSavedChunkCache = std::move(other.mSavedChunkCache);
    mMaps = std::move(other.mMaps);
    mStructureGuard = std::move(other.mStructureGuard);
    mIncomingChanges = std::move(other.mIncomingChanges);
    mPendingBlockChanges = std::move(other.mPendingBlockChanges);
    mPendingBlockChangeCount = other.mPendingBlockChangeCount;
    other.mPendingBlockChangeCount = 0;
    mLiquidTick = other.mLiquidTick;
    mBlockUpdates.moveStateFrom(std::move(other.mBlockUpdates));
    mLiquidPhysics.moveStateFrom(std::move(other.mLiquidPhysics));
    mNamedTicks = std::move(other.mNamedTicks);
    mNeighborChanges = std::move(other.mNeighborChanges);
    mDeferredNeighbourUpdates = std::move(other.mDeferredNeighbourUpdates);
    mExperiments = std::move(other.mExperiments);
    mBaseGameVersion = other.mBaseGameVersion;
    mVillageManager = std::move(other.mVillageManager);
    mPoiManager = std::move(other.mPoiManager);
    mGameRules = std::move(other.mGameRules);
    mRulesOwner = other.mRulesOwner;
    mPacketBroadcaster = std::move(other.mPacketBroadcaster);
    mBlockLightQueue = std::move(other.mBlockLightQueue);
    mBlockActors.moveStateFrom(std::move(other.mBlockActors));
    _detachActors(*mActorRegistry, mOwnedActorRegistry != nullptr ? nullptr : &previousDimension);
    mOwnedActorRegistry.swap(other.mOwnedActorRegistry);
    std::swap(mActorRegistry, other.mActorRegistry);
    // the moved-from level must not close a world's registry it no longer belongs to
    if (other.mOwnedActorRegistry == nullptr) {
        other.mOwnedActorRegistry = createActorRegistry();
        other.mActorRegistry = other.mOwnedActorRegistry.get();
    }
    const auto actors = std::as_const(*mActorRegistry).view<const ActorOwnerComponent, const DimensionTypeComponent>();
    for (const auto [entity, owner, type]: actors.each()) {
        if (mOwnedActorRegistry != nullptr || type.mDimensionType == mDimension)
            owner.mActor->moveToLevel(*this);
    }
    return *this;
}

void Level::addParticle(const Particle &particle) {
    if (!mPacketBroadcaster)
        return;

    const std::unique_ptr<Packet> packet = particle.encode();
    if (packet != nullptr)
        mPacketBroadcaster(*this, particle.getPosition(), *packet);
}

bool Level::openStorage(const std::string &worldsDirectory) {
    if (!mStorage.open(worldsDirectory, mName, getDimensionId()))
        return false;

    mSavedChunkCache.clear();
    mStructureGuard.clear();

    if (mDimension == DimensionType::Overworld) {
        Tag levelDat;
        if (mStorage.readLevelDat(levelDat)) {
            mWorldTick = std::max<int64_t>(0, levelDat.getLong("currentTick"));
            if (levelDat.contains("Time"))
                setTime(levelDat.getLong("Time"));

            const bool reseeded = levelDat.contains("RandomSeed") && levelDat.getLong("RandomSeed") != mSeed;
            if (reseeded)
                mSeed = levelDat.getLong("RandomSeed");

            const auto generator = (DimensionFactory::GeneratorType) levelDat.getInt(
                    "Generator", (int32_t) DimensionFactory::GeneratorType::Overworld);
            if (!mGeneratorName.empty()) {
                if (reseeded && !useGenerator(mGeneratorName))
                    return false;
            } else if (reseeded || generator == DimensionFactory::GeneratorType::Flat)
                mGenerator = DimensionFactory::createGenerator(mDimension, mSeed, generator,
                                                               levelDat.getString("FlatWorldLayers"));

            mWorldStartCount = (uint32_t) levelDat.getLong("worldStartCount", DEFAULT_WORLD_START_COUNT);
            mExperiments = readExperiments(levelDat);
            mBaseGameVersion = BaseGameVersion::parse(levelDat.getString("baseGameVersion"));
            mBonusChestEnabled = levelDat.getByte("bonusChestEnabled", 0) != 0;
            mBonusChestSpawned = levelDat.getByte("bonusChestSpawned", 0) != 0;
            mLoadedInCreative = levelDat.getByte("hasBeenLoadedInCreative", 0) != 0;
            mEducationFeaturesEnabled = levelDat.getByte("educationFeaturesEnabled", 0) != 0;
            mEducationOffer = levelDat.getInt("eduOffer", 0);

            if (levelDat.contains("SpawnY") && levelDat.getInt("SpawnY") != UNSET_SPAWN_Y)
                setSpawnPosition(
                        Vector3i(levelDat.getInt("SpawnX"), levelDat.getInt("SpawnY"), levelDat.getInt("SpawnZ")));
        }

        if (!mHasSpawnPosition) {
            mDefaultSpawnPosition = _findWorldSpawn();
            mHasDefaultSpawnPosition = true;
        }

        saveLevelDat();
    }

    mVillageManager.load(*this, mOwner != nullptr ? mOwner->getCurrentTick() : 0);
    return true;
}

void Level::saveLevelDat() {
    const Vector3i spawn = mHasSpawnPosition          ? mSpawnPosition
                           : mHasDefaultSpawnPosition ? mDefaultSpawnPosition
                                                      : Vector3i(0, UNSET_SPAWN_Y, 0);
    mStorage.writeLevelDat(mName, spawn.x, spawn.y, spawn.z, 0, 1, mSeed, mTime, mWorldTick, mBonusChestEnabled,
                           mBonusChestSpawned,
                           (int64_t) (uint32_t) (mWorldStartCount - 1),
                           mLoadedInCreative
                                   || (mOwner != nullptr
                                       && mOwner->getProperties().getGameType() == GameType::Creative),
                           mGeneratorName);
}

bool Level::attachStorage(Level &overworld) {
    mSavedChunkCache.clear();
    if (!mStorage.attach(overworld.mStorage, getDimensionId()))
        return false;

    mVillageManager.load(*this, mOwner != nullptr ? mOwner->getCurrentTick() : 0);
    return true;
}

void Level::saveAll(bool wait) {
    if (!mStorage.isOpen())
        return;

    const uint64_t failures = mStorage.getWriteFailures();
    const bool async = mChunkWorker != nullptr && mChunkWorker->isRunning();
    if (wait && async) {
        mChunkWorker->waitForSaves();
        while (drainCompletedChunks() != 0) {
        }
    }

    _storeWaitingEntities(wait);
    mVillageManager.save(*this);
    _savePregen();
    if (mDimension == DimensionType::Overworld) {
        saveWeather();
        saveGameRules();
        saveLevelDat();
        _saveLoadedMaps();
    }

    if (wait || !async) {
        while (!mIncomingChanges.empty())
            processGeneratedChanges();
    }

    if (wait || !async) {
        _finishPendingChangeWrite(true);
        _flushPendingBlockChanges(true);
        mParkedChangesToFlush = 0;
    } else {
        // parked changes written over the next ticks, a batch at a time: the save covers what its chunks
        // spilled into neighbours
        mParkedChangesToFlush = mPendingBlockChangeCount;
        _flushParkedChanges();
    }

    size_t saved = 0;
    // a full save covers what a background save still has queued
    if (wait || !async) {
        mDeferredSaves.clear();
        mIdleSaves.clear();
        _flushEntityErasures(true);
    }

    for (auto &entry: mChunks) {
        _syncPendingTicks(entry.second);
        if (!entry.second.isDirty()
            && (mChunkWorker == nullptr || !mChunkWorker->hasFailedSave(entry.second.getX(), entry.second.getZ())))
            continue;

        // copying every dirty chunk at once stalls the tick for seconds after a generation burst:
        // processDeferredSaves() copies a few per tick
        if (async && !wait) {
            mDeferredSaves.push_back(entry.first);
            continue;
        }

        if (async) {
            // copy: resident chunks belong to the main thread and keep changing during the save
            std::unique_ptr<LevelChunk> copy(new LevelChunk(entry.second));
            copy->invalidateNetworkCaches();
            mChunkWorker->requestSave(std::move(copy));
            entry.second.clearDirty();
            _markChunkSaved(entry.first);
            saved++;
            continue;
        }

        if (mStorage.saveChunk(entry.second)) {
            entry.second.clearDirty();
            _markChunkSaved(entry.first);
            saved++;
        }
    }

    if (saved != 0)
        LOG_INFO(LogAreaID::Server, "Saved %zu chunk(s) for level %s", saved, mName.c_str());
    if (wait) {
        const bool workerSuccess = !async || mChunkWorker->waitForSaves();
        if (!workerSuccess || mStorage.getWriteFailures() != failures)
            throw std::runtime_error("Could not save level: " + mName);
    }
}

bool Level::saveEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &entities) {
    return mStorage.saveEntities(chunkX, chunkZ, entities);
}

bool Level::beginStorageBatch() {
    return mStorage.beginBatch();
}

bool Level::commitStorageBatch(SaveTransaction *transaction) {
    return mStorage.commitBatch(transaction);
}

void Level::discardStorageBatch() {
    mStorage.discardBatch();
}

bool Level::appendEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &entities) {
    return mStorage.appendEntities(chunkX, chunkZ, entities);
}

std::vector<Tag> Level::loadEntities(int32_t chunkX, int32_t chunkZ) {
    if (!mStorage.isOpen())
        return std::vector<Tag>();

    std::vector<Tag> entities = mStorage.loadEntities(chunkX, chunkZ);
    // the caller spawns them or stores them with the others
    if (auto waiting = mWaitingEntities.extract(_packChunk(chunkX, chunkZ))) {
        entities.insert(entities.end(), std::make_move_iterator(waiting.mapped().begin()),
                        std::make_move_iterator(waiting.mapped().end()));
    }
    if (mErasingEntities.empty())
        return entities;

    entities.erase(std::remove_if(entities.begin(), entities.end(),
                                  [this](const Tag &entity) {
                                      return mErasingEntities.count(entity.getLong("UniqueID", 0)) != 0;
                                  }),
                   entities.end());
    return entities;
}

bool Level::hasStoredEntity(int64_t uniqueId) const {
    return mStorage.isOpen() && mErasingEntities.count(uniqueId) == 0 && mStorage.hasEntity(uniqueId);
}

void Level::eraseEntity(int64_t uniqueId) {
    if (!mStorage.isOpen() || !mErasingEntities.insert(uniqueId).second)
        return;

    mQueuedEntityErasures.push_back(uniqueId);
    if (mChunkWorker == nullptr || !mChunkWorker->isRunning())
        _flushEntityErasures(false);
}

void Level::_flushEntityErasures(bool wait) {
    if (mEntityEraseWrite.valid()) {
        if (!wait && mEntityEraseWrite.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;

        if (mEntityEraseWrite.get()) {
            for (const int64_t uniqueId: mErasingEntityBatch)
                mErasingEntities.erase(uniqueId);
        } else {
            mQueuedEntityErasures.insert(mQueuedEntityErasures.end(), mErasingEntityBatch.begin(),
                                        mErasingEntityBatch.end());
        }
        mErasingEntityBatch.clear();
    }

    if (mQueuedEntityErasures.empty())
        return;

    if (wait || mChunkWorker == nullptr || !mChunkWorker->isRunning()) {
        if (mStorage.eraseEntities(mQueuedEntityErasures)) {
            for (const int64_t uniqueId: mQueuedEntityErasures)
                mErasingEntities.erase(uniqueId);
            mQueuedEntityErasures.clear();
        }
        return;
    }

    mErasingEntityBatch.swap(mQueuedEntityErasures);
    mEntityEraseWrite = mChunkWorker->requestEraseEntities(mErasingEntityBatch);
}

void Level::saveTickingArea(const std::string &id, const Tag &area) {
    if (!mStorage.isOpen())
        return;

    mStorage.saveTickingArea(id, area);
}

void Level::eraseTickingArea(const std::string &id) {
    if (!mStorage.isOpen())
        return;

    mStorage.eraseTickingArea(id);
}

std::vector<std::pair<std::string, Tag>> Level::loadTickingAreas() {
    if (!mStorage.isOpen())
        return std::vector<std::pair<std::string, Tag>>();

    return mStorage.loadTickingAreas();
}

bool Level::saveSavedData(const std::string &key, const Tag &data, bool wrapped) {
    return mStorage.saveSavedData(key, data, wrapped);
}

bool Level::loadSavedData(const std::string &key, Tag &data, bool wrapped) {
    return mStorage.loadSavedData(key, data, wrapped);
}

bool Level::saveBlockEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &blockEntities) {
    return mStorage.saveBlockEntities(chunkX, chunkZ, blockEntities);
}

std::vector<Tag> Level::loadBlockEntities(int32_t chunkX, int32_t chunkZ) {
    if (!mStorage.isOpen())
        return std::vector<Tag>();

    return mStorage.loadBlockEntities(chunkX, chunkZ);
}

void Level::finishGeneration() {
    _savePregen();
    mPregenActive = false;
    mPregenKeys.clear();
    if (mChunkWorker == nullptr || !mChunkWorker->isRunning())
        return;

    mChunkWorker->discardPendingGeneration();
    mChunkWorker->waitForSaves();
}

void Level::closeStorage() {
    _savePregen();
    mPregenActive = false;
    mPregenKeys.clear();
    if (mChunkWorker != nullptr) {
        mChunkWorker->discardPendingGeneration();
        mChunkWorker->stop();
        _finishPendingChangeWrite(true);
        while (drainCompletedChunks() != 0) {
        }
        for (auto &entry: mChunks) {
            if (mChunkWorker->hasFailedSave(entry.second.getX(), entry.second.getZ()))
                entry.second.markDirty();
        }
        mChunkWorker.reset();
    }
    mPendingChunks.clear();
    try {
        saveAll(true);
    } catch (...) {
        mStorage.close();
        throw;
    }

    mStorage.close();
    mSavedChunkCache.clear();
}

Vector3i Level::getSpawnPosition() const {
    if (mHasSpawnPosition)
        return mSpawnPosition;

    if (mHasDefaultSpawnPosition)
        return mDefaultSpawnPosition;

    return Vector3i(0, mGenerator->getSpawnY(), 0);
}

void Level::setOwner(ServerNetworkHandler *owner) {
    mOwner = owner;
    mSpawnProtectionRadius = owner ? owner->getProperties().getSpawnProtection() : -1;
    mSpawnProtectionOnCorner = owner != nullptr && owner->getProperties().isSpawnProtectionOnCorner();
    mLiquidPhysics.setPendingTickLimit(owner != nullptr ? owner->getProperties().getMaxPendingTicksPerChunk() : 0);
}

bool Level::isWithinSpawnRadius(const Vector3i &position, int radius) const {
    // the world spawn is in the overworld: 0, 0 of the nether or the end is no spawn
    if (radius < 0 || mDimension != DimensionType::Overworld)
        return false;
    const Vector3i spawn = mHasSpawnPosition ? mSpawnPosition
                           : mHasDefaultSpawnPosition ? mDefaultSpawnPosition : Vector3i(0, 0, 0);
    const int64_t dx = (int64_t) position.x - spawn.x;
    const int64_t dz = (int64_t) position.z - spawn.z;
    const int64_t r = radius;
    // the block at 0 is on the far side of the corner at 0: one less there
    const int64_t last = mSpawnProtectionOnCorner && r > 0 ? r - 1 : r;
    return dx >= -r && dx <= last && dz >= -r && dz <= last;
}

bool Level::isSpawnProtected(const Vector3i &position, const BlockState &state) {
    if (mSpawnProtectionRadius < 0)
        return false;
    if (isSpawnProtected(position))
        return true;
    const Block *block = VanillaBlocks::fromState(state);
    if (!block)
        return false;
    for (const Vector3i &part: block->getAffectedBlocks(*this, position, state)) {
        if (isSpawnProtected(part))
            return true;
    }
    return false;
}

void Level::setSpawnPosition(const Vector3i &position) {
    // settle blocks already in transit before moving the protected boundary
    if (mOwner != nullptr)
        PistonSystem::finishMoves(*mOwner, *this);
    mSpawnPosition = position;
    mHasSpawnPosition = true;
}

Vector3f Level::getSpawnPositionForPlayer() {
    const Vector3i spawn = mDrySpawn.settle(*this, findSafeSpawn(getSpawnPosition()));
    return Vector3f((float) spawn.x + 0.5f, (float) spawn.y, (float) spawn.z + 0.5f);
}

int32_t Level::getMoonPhase() const {
    return (int32_t) (((mTime / TICKS_PER_DAY) % 8 + 8) % 8);
}

float Level::getMoonBrightness() const {
    static const float MOON_BRIGHTNESS[] = {1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.25f, 0.5f, 0.75f};
    return MOON_BRIGHTNESS[getMoonPhase()];
}

float Level::getRegionalDifficulty(int32_t difficulty) const {
    if (difficulty <= 0)
        return 0.0f;

    const float timeFactor = std::min(std::max((float) mTime - 0.5f, 0.0f) * 0.25f, 0.25f);
    const float moonFactor = std::min(getMoonBrightness() * 0.25f, timeFactor);

    float bonus = moonFactor + (difficulty == 3 ? 0.5f : 0.375f);
    if (difficulty == 1)
        bonus *= 0.5f;

    const float total = (timeFactor + 0.75f + bonus) * (float) difficulty;
    if (total < 2.0f)
        return 0.0f;

    return total <= 4.0f ? (total - 2.0f) * 0.5f : 1.0f;
}

bool Level::isStandable(int32_t x, int32_t y, int32_t z) {
    const auto isLiquid = [](const std::string &name) {
        return name == BlockNames::WATER || name == "minecraft:flowing_water" || name == BlockNames::LAVA
               || name == "minecraft:flowing_lava";
    };

    const std::string below = getBlockState(x, y - 1, z).mName;
    const bool supported = isSolidAt(x, y - 1, z) || below == BlockNames::WATER || below == "minecraft:flowing_water";

    return supported && !isSolidAt(x, y, z) && !isLiquid(getBlockState(x, y, z).mName) && !isSolidAt(x, y + 1, z)
           && !isLiquid(getBlockState(x, y + 1, z).mName);
}

Vector3i Level::findSafeSpawn(const Vector3i &around) {
    if (around.y > LevelChunk::MIN_Y && around.y < LevelChunk::MAX_Y && isStandable(around.x, around.y, around.z))
        return around;

    const int32_t top = _topSolidOrLiquidY(around.x, around.z);
    for (int32_t y = std::max(top + 1, LevelChunk::MIN_Y + 1); y < LevelChunk::MAX_Y; ++y) {
        if (isStandable(around.x, y, around.z))
            return Vector3i(around.x, y, around.z);
    }

    return Vector3i(around.x, top + 1, around.z);
}

int32_t Level::_topSolidOrLiquidY(int32_t x, int32_t z) {
    for (int32_t y = LevelChunk::MAX_Y; y > LevelChunk::MIN_Y; --y) {
        if (getBlockState(x, y, z).mName != BlockNames::AIR)
            return y;
    }

    return LevelChunk::MIN_Y;
}

Vector3i Level::_findWorldSpawn() {
    const Vector2i column = mGenerator->findSpawnColumn();
    if (const std::optional<Vector3i> ground = DrySpawn::findAround(*this, column.x, column.y))
        return *ground;

    return Vector3i(column.x, _topSolidOrLiquidY(column.x, column.y) + 1, column.y);
}

int64_t Level::_packChunk(int32_t x, int32_t z) {
    return ((int64_t) x << 32) | (uint32_t) z;
}

void Level::_generate(LevelChunk &chunk) {
    if (!mGenerator->canFail()) {
        mGenerator->generate(chunk);
        return;
    }
    if (!mGenerator->tryGenerate(chunk))
        return;
    LightSystem::computeHeightmap(chunk);
    LightSystem::computeBlockLight(chunk);
}

bool Level::useGenerator(const std::string &name) {
    std::unique_ptr<ChunkGenerator> generator = GeneratorRegistry::create(
            name, mDimension, mSeed, DimensionFactory::GeneratorType::Overworld, std::string());
    if (generator == nullptr)
        return false;

    mGenerator = std::move(generator);
    mGeneratorName = name;
    return true;
}

LevelChunk &Level::getChunk(int32_t chunkX, int32_t chunkZ) {
    if (LevelChunk *resident = peekChunkPtr(chunkX, chunkZ))
        return *resident;

    const int64_t key = _packChunk(chunkX, chunkZ);

    // a synchronous read never overtakes an older pending-change write; streaming retries instead of
    // waiting on the tick thread
    if (mPendingChangeWrite.valid() && mPersistingChangeKeys.count(key) != 0)
        _finishPendingChangeWrite(true);

    LevelChunk chunk(chunkX, chunkZ);
    chunk.setDimension(mDimension);

    const bool generated = !mStorage.isOpen() || !mStorage.loadChunk(chunk);
    if (generated)
        _generate(chunk);

    if (mStorage.isOpen() && mPendingChunks.find(key) == mPendingChunks.end()) {
        const auto stored = mStorage.loadPendingBlockChanges(chunkX, chunkZ);
        for (const auto &change: stored) {
            if (change.mY >= LevelChunk::MIN_Y && change.mY <= LevelChunk::MAX_Y)
                chunk.setBlock(change.mX & 15, change.mY, change.mZ & 15, *change.mState);
        }
        if (!stored.empty()) {
            if (hasSkyLight())
                LightSystem::computeHeightmap(chunk);
            LightSystem::computeBlockLight(chunk);
            mStorage.erasePendingBlockChanges(chunkX, chunkZ);
        }
    }

    mPendingChunks.erase(key);

    LevelChunk &inserted = mChunks.emplace(key, std::move(chunk)).first->second;
    _trackActiveChunk(key, &inserted);
    _loadPendingTicks(inserted);
    _replayPendingChanges(key);
    _refreshChunkShapes(chunkX, chunkZ);
    if (mOwner != nullptr)
        RedstoneSystem::onChunkLoaded(*mOwner, *this, inserted);
    _notifyChunkLoad(chunkX, chunkZ, generated, generated && inserted.isPopulated(), ChunkLoadPath::Synchronous);
    return inserted;
}

LevelChunk &Level::generateTerrainChunk(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);

    auto it = mChunks.find(key);
    if (it != mChunks.end())
        return it->second;

    LevelChunk chunk(chunkX, chunkZ);
    chunk.setDimension(mDimension);
    _generate(chunk);

    LevelChunk &inserted = mChunks.emplace(key, std::move(chunk)).first->second;
    _trackActiveChunk(key, &inserted);
    _notifyChunkLoad(chunkX, chunkZ, true, inserted.isPopulated(), ChunkLoadPath::Synchronous);
    return inserted;
}

LevelChunk &Level::insertChunk(LevelChunk chunk) {
    const int64_t key = _packChunk(chunk.getX(), chunk.getZ());
    chunk.setDimension(mDimension);
    auto result = mChunks.emplace(key, std::move(chunk));
    LevelChunk &inserted = result.first->second;
    if (result.second) {
        _trackActiveChunk(key, &inserted);
        _loadPendingTicks(inserted);
        _refreshChunkShapes(inserted.getX(), inserted.getZ());
        if (mOwner != nullptr)
            RedstoneSystem::onChunkLoaded(*mOwner, *this, inserted);
        _notifyChunkLoad(inserted.getX(), inserted.getZ(), false, false, ChunkLoadPath::Synchronous);
    }
    return inserted;
}

void Level::_notifyChunkLoad(int32_t x, int32_t z, bool generated, bool populated, ChunkLoadPath path) {
    if (mOwner == nullptr)
        return;

    const LevelAfterSignals &signals = mOwner->getEventBus().after();
    if (!signals.mChunkLoad.hasSubscribers() && !(populated && signals.mChunkPopulate.hasSubscribers()))
        return;

    ChunkLoadNotification notification{mChunkLoadNotification, _packChunk(x, z), path};
    mChunkLoadNotification = &notification;
    struct Release {
        ChunkLoadNotification *&mCurrent;
        ChunkLoadNotification *mPrevious;
        ~Release() { mCurrent = mPrevious; }
    } release{mChunkLoadNotification, notification.mPrevious};

    emitChunkEvent(*this, &LevelAfterSignals::mChunkLoad, x, z, generated);
    if (populated && !notification.mRemoved && isChunkPopulated(x, z))
        emitChunkEvent(*this, &LevelAfterSignals::mChunkPopulate, x, z, true);
}

bool Level::_isNotifyingSynchronousChunk(int64_t key) const {
    // a synchronous caller still needs the resident reference when the callbacks return
    for (const ChunkLoadNotification *notice = mChunkLoadNotification; notice != nullptr; notice = notice->mPrevious) {
        if (notice->mKey == key && notice->mPath == ChunkLoadPath::Synchronous)
            return true;
    }
    return false;
}

void Level::_refreshChunkShapes(int32_t chunkX, int32_t chunkZ) {
    // neighbours too: a connection held at an unloaded chunk border resolves on its arrival
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz) {
            const LevelChunk *chunk = peekChunkPtr(chunkX + dx, chunkZ + dz);
            if (chunk == nullptr)
                continue;
            for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index) {
                const SubChunk &section = chunk->getSubChunk(index);
                if (!section.hasDynamicShapes())
                    continue;
                for (int x = 0; x < 16; ++x) {
                    for (int z = 0; z < 16; ++z) {
                        for (int y = 0; y < 16; ++y) {
                            const int worldY = (index + LevelChunk::LOWEST_SUB_CHUNK_Y) * 16 + y;
                            const BlockState &state = section.getBlock(x, y, z);
                            const Block *block = VanillaBlocks::fromState(state);
                            if (block == nullptr || !block->hasDynamicShape())
                                continue;
                            const Vector3i position(chunk->getX() * 16 + x, worldY, chunk->getZ() * 16 + z);
                            const BlockState shaped = block->updateShape(*this, position, state);
                            if (!(shaped == state))
                                setBlock(position, shaped, false);
                        }
                    }
                }
            }
        }
    }
}

// ticks change without dirtying the blocks: a chunk is saved again when its record differs
void Level::_syncPendingTicks(LevelChunk &chunk) {
    bool changed = mLiquidPhysics.savePendingTicks(chunk);
    std::string named = mNamedTicks.save(chunk.getX(), chunk.getZ(), getMinY());
    if (named != chunk.getNamedTicks()) {
        chunk.setNamedTicks(std::move(named));
        changed = true;
    }
    if (changed)
        chunk.markDirty();
}

void Level::_loadPendingTicks(LevelChunk &chunk) {
    mLiquidPhysics.loadPendingTicks(chunk);
    mNamedTicks.load(chunk.getX(), chunk.getZ(), getMinY(), chunk.getNamedTicks(),
                     mOwner != nullptr ? mOwner->getCurrentTick() : 0);
}

void Level::_dropPendingTicks(int32_t chunkX, int32_t chunkZ) {
    mLiquidPhysics.dropPendingTicks(chunkX, chunkZ);
    mNamedTicks.drop(chunkX, chunkZ);
    std::erase_if(mDeferredNeighbourUpdates, [=](const DeferredNeighbourUpdate &update) {
        return (update.mChanged.x >> 4) == chunkX && (update.mChanged.z >> 4) == chunkZ;
    });
}

LevelChunk Level::extractChunk(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);

    auto it = mChunks.find(key);
    if (it == mChunks.end() || _isNotifyingSynchronousChunk(key)) {
        LevelChunk empty(chunkX, chunkZ);
        empty.setDimension(mDimension);
        return empty;
    }

    LevelChunk chunk = std::move(it->second);
    _trackActiveChunk(key, nullptr);
    mChunks.erase(it);
    RedstoneSystem::onChunkUnloaded(*this, chunkX, chunkZ);
    gChunkEpoch.fetch_add(1, std::memory_order_relaxed);
    _dropPendingTicks(chunkX, chunkZ);
    return chunk;
}

void Level::dropChunk(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    if (_isNotifyingSynchronousChunk(key))
        return;

    _trackActiveChunk(key, nullptr);
    mChunks.erase(key);
    if (mTerrainCache != nullptr && mOwner == nullptr) {
        // decoration scratch chunks belong to one worker: invalidating the live world's memos
        // on every scratch removal makes every worker compete for the same cache line
        ChunkMemo &memo = chunkMemo(key);
        if (memo.mLevel == this && memo.mKey == key)
            memo.mLevel = nullptr;
    } else {
        RedstoneSystem::onChunkUnloaded(*this, chunkX, chunkZ);
        gChunkEpoch.fetch_add(1, std::memory_order_relaxed);
    }
    _dropPendingTicks(chunkX, chunkZ);
}

void Level::_queueGeneratedChanges(std::vector<GeneratedBlockChange> changes) {
    if (changes.empty())
        return;

    mIncomingChanges.insert(mIncomingChanges.end(), std::make_move_iterator(changes.begin()),
                            std::make_move_iterator(changes.end()));
}

// a worker decorates a copy of the chunk: what is built in the original meanwhile goes on top of its result
void Level::_keepWhilePopulating(const LevelChunk &chunk, int32_t x, int32_t y, int32_t z, int layer) {
    if (chunk.isPopulated())
        return;
    const int64_t key = _packChunk(x >> 4, z >> 4);
    if (mPendingChunks.count(key) != 0)
        mPopulatingEdits[key].push_back({x, y, z, layer, &chunk.getBlock(x & 15, y, z & 15, layer)});
}

void Level::_replayPendingChanges(int64_t key) {
    auto pending = mPendingBlockChanges.find(key);
    if (pending == mPendingBlockChanges.end())
        return;

    std::vector<GeneratedBlockChange> changes = std::move(pending->second);
    mPendingBlockChangeCount -= changes.size();
    mPendingBlockChanges.erase(pending);
    _queueGeneratedChanges(std::move(changes));
}

// older than anything parked or applied since the task left: a resident chunk gets them at once, else
// they go before the blocks parked meanwhile
void Level::_restoreSpilledChanges(int64_t key, std::vector<GeneratedBlockChange> changes) {
    if (changes.empty())
        return;

    if (mChunks.find(key) != mChunks.end() && mPendingChunks.find(key) == mPendingChunks.end()) {
        _applyGeneratedChanges(changes);
        return;
    }

    std::vector<GeneratedBlockChange> &parked = mPendingBlockChanges[key];
    mPendingBlockChangeCount += changes.size();
    changes.insert(changes.end(), std::make_move_iterator(parked.begin()), std::make_move_iterator(parked.end()));
    parked = std::move(changes);
}

void Level::_applyGeneratedChanges(const std::vector<GeneratedBlockChange> &changes) {
    // features spill into the same few columns: relit once per column after the batch, same light
    std::unordered_map<int64_t, std::pair<LevelChunk *, std::bitset<256>>> touchedColumns;
    int64_t lastKey = 0;
    LevelChunk *lastChunk = nullptr;
    bool lastParked = false;
    bool haveLast = false;

    for (const GeneratedBlockChange &change: changes) {
        if (change.mY < LevelChunk::MIN_Y || change.mY > LevelChunk::MAX_Y)
            continue;

        const int32_t chunkX = change.mX >> 4;
        const int32_t chunkZ = change.mZ >> 4;
        const int64_t key = _packChunk(chunkX, chunkZ);

        if (!haveLast || key != lastKey) {
            lastKey = key;
            lastChunk = peekChunkPtr(chunkX, chunkZ);
            lastParked = lastChunk == nullptr || mPendingChunks.find(key) != mPendingChunks.end();
            haveLast = true;
        }

        LevelChunk *chunk = lastChunk;
        // absent or loading chunk: kept aside, replayed on arrival or merged into storage on save
        if (lastParked) {
            mPendingBlockChanges[key].push_back(change);
            ++mPendingBlockChangeCount;
            continue;
        }

        const int32_t localX = change.mX & 15;
        const int32_t localZ = change.mZ & 15;

        // both interned: equal exactly when the same object
        const BlockState &previous = chunk->getBlock(localX, change.mY, localZ, change.mLayer);
        if (&previous == change.mState)
            continue;

        const int32_t previousLight = BlockLightProperties::packed(previous);
        const int32_t nextLight = BlockLightProperties::packed(*change.mState);
        chunk->setBlock(localX, change.mY, localZ, change.mLayer, *change.mState);
        ++mBlockRevision;
        std::pair<LevelChunk *, std::bitset<256>> &touched = touchedColumns[key];
        touched.first = chunk;

        // mostly stone variants swapped: same light properties keep height and sky light, and an opaque
        // non-emitter holds no block light either way
        if (previousLight == nextLight) {
            if (!BlockLightProperties::isTransparent(nextLight) && BlockLightProperties::lightLevel(nextLight) == 0)
                continue;
        } else {
            touched.second.set((size_t) (localX * 16 + localZ));
            if (chunk->hasSkyLight())
                mSkyLightQueue.mBlocks.insert(LightSystem::packPosition(change.mX, change.mY, change.mZ));
        }
        addBlockLightUpdate(change.mX, change.mY, change.mZ);
    }

    for (const auto &entry: touchedColumns) {
        mRepopulatedChunks.insert(entry.first);
        if (entry.second.second.none())
            continue;

        for (size_t column = 0; column < 256; ++column) {
            if (entry.second.second.test(column))
                LightSystem::relightColumn(*entry.second.first, (int) (column / 16), (int) (column % 16),
                                           mSkyLightQueue);
        }
    }
}

size_t Level::processGeneratedChanges() {
    _flushParkedChanges();
    if (mIncomingChanges.empty())
        return 0;

    // until the budget is spent, at least one batch: a backlog uses spare time, a busy tick grows by one
    // batch at most
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + GENERATED_CHANGES_BUDGET;
    std::vector<GeneratedBlockChange> batch;
    size_t applied = 0;
    do {
        const size_t count = std::min(mIncomingChanges.size(), GENERATED_CHANGES_BATCH);
        batch.clear();
        batch.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            batch.push_back(std::move(mIncomingChanges.front()));
            mIncomingChanges.pop_front();
        }

        _applyGeneratedChanges(batch);
        applied += count;
    } while (!mIncomingChanges.empty() && std::chrono::steady_clock::now() < deadline);

    return applied;
}

void Level::_finishPendingChangeWrite(bool wait) {
    if (!mPendingChangeWrite.valid())
        return;
    if (!wait && mPendingChangeWrite.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;

    auto failed = mPendingChangeWrite.get();
    mPersistingChangeCount = 0;
    mPersistingChangeKeys.clear();
    if (failed.empty())
        return;

    // failed writes keep their payload, ahead of changes received meanwhile: a retry keeps the newest
    // state per position
    mPendingBlockChangeCount += failed.size();
    std::unordered_map<int64_t, std::vector<GeneratedBlockChange>> older;
    for (GeneratedBlockChange &change: failed)
        older[_packChunk(change.mX >> 4, change.mZ >> 4)].push_back(std::move(change));

    for (auto &entry: older) {
        auto &newer = mPendingBlockChanges[entry.first];
        entry.second.insert(entry.second.end(), std::make_move_iterator(newer.begin()),
                            std::make_move_iterator(newer.end()));
        newer = std::move(entry.second);
    }
}

void Level::_flushParkedChanges() {
    if (mParkedChangesToFlush == 0 && mPendingBlockChangeCount <= PARKED_CHANGES_IN_MEMORY) {
        _finishPendingChangeWrite(false);
        return;
    }

    const size_t before = mPendingBlockChangeCount;
    _flushPendingBlockChanges(false);
    const size_t handed = before > mPendingBlockChangeCount ? before - mPendingBlockChangeCount : 0;
    mParkedChangesToFlush = handed >= mParkedChangesToFlush || mPendingBlockChangeCount == 0
                                    ? 0
                                    : mParkedChangesToFlush - handed;
}

// true: nothing parked or in flight for the eight neighbours; else starts writing theirs if no write runs;
// only for early saves: storage never merges every parked change as it arrives
bool Level::_persistSpillAround(int32_t chunkX, int32_t chunkZ) {
    _finishPendingChangeWrite(false);

    bool settled = true;
    std::vector<int64_t> keys;
    std::vector<GeneratedBlockChange> batch;
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz) {
            if (dx == 0 && dz == 0)
                continue;

            const int64_t key = _packChunk(chunkX + dx, chunkZ + dz);
            if (mPersistingChangeKeys.count(key) != 0) {
                settled = false;
                continue;
            }

            const auto parked = mPendingBlockChanges.find(key);
            if (parked == mPendingBlockChanges.end())
                continue;

            settled = false;
            if (mPendingChangeWrite.valid() || mPendingChunks.find(key) != mPendingChunks.end())
                continue;

            keys.push_back(key);
            mPendingBlockChangeCount -= parked->second.size();
            batch.insert(batch.end(), std::make_move_iterator(parked->second.begin()),
                         std::make_move_iterator(parked->second.end()));
            mPendingBlockChanges.erase(parked);
        }
    }

    if (keys.empty())
        return settled;

    mPersistingChangeKeys.insert(keys.begin(), keys.end());
    mPersistingChangeCount = batch.size();
    mPendingChangeWrite = mChunkWorker->requestPersistChanges((int32_t) (keys.front() >> 32),
                                                              (int32_t) (keys.front() & 0xffffffff), std::move(batch));
    return false;
}

void Level::_flushPendingBlockChanges(bool includeInFlight) {
    _finishPendingChangeWrite(includeInFlight);
    if (!mStorage.isOpen())
        return;
    if (mPendingChangeWrite.valid())
        return;

    for (auto it = mPendingBlockChanges.begin(); it != mPendingBlockChanges.end();) {
        if (!includeInFlight && mPendingChunks.find(it->first) != mPendingChunks.end()) {
            ++it;
            continue;
        }

        if (!includeInFlight && mChunkWorker != nullptr && mChunkWorker->isRunning()) {
            const int64_t first = it->first;
            std::vector<GeneratedBlockChange> batch;
            while (it != mPendingBlockChanges.end() && mPersistingChangeKeys.size() < MAX_PERSIST_BATCH_CHUNKS) {
                if (mPendingChunks.find(it->first) != mPendingChunks.end()) {
                    ++it;
                    continue;
                }

                mPersistingChangeKeys.insert(it->first);
                batch.insert(batch.end(), std::make_move_iterator(it->second.begin()),
                             std::make_move_iterator(it->second.end()));
                it = mPendingBlockChanges.erase(it);
            }

            mPersistingChangeCount = batch.size();
            mPendingBlockChangeCount -= mPersistingChangeCount;
            mPendingChangeWrite = mChunkWorker->requestPersistChanges((int32_t) (first >> 32),
                                                                      (int32_t) (first & 0xffffffff), std::move(batch));
            return;
        }

        const size_t count = it->second.size();
        if (mStorage.mergePendingBlockChanges((int32_t) (it->first >> 32), (int32_t) (it->first & 0xffffffff),
                                              it->second)) {
            mPendingBlockChangeCount -= count;
            it = mPendingBlockChanges.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<int64_t> Level::consumeRepopulatedChunks() {
    std::vector<int64_t> chunks(mRepopulatedChunks.begin(), mRepopulatedChunks.end());
    mRepopulatedChunks.clear();
    return chunks;
}

bool Level::isChunkResident(int32_t chunkX, int32_t chunkZ) const {
    // the chunk asked about is most often the one just looked up
    const int64_t key = _packChunk(chunkX, chunkZ);
    const ChunkMemo &memo = chunkMemo(key);
    if (memo.mLevel == this && memo.mKey == key && memo.mEpoch == gChunkEpoch.load(std::memory_order_relaxed))
        return true;
    return mChunks.find(key) != mChunks.end();
}

void Level::registerChunkLoader(uint64_t loaderId, int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    mChunkLoaders[key].insert(loaderId);
    mUnloadQueue.erase(key);
}

bool Level::unregisterChunkLoader(uint64_t loaderId, int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);

    auto entry = mChunkLoaders.find(key);
    if (entry == mChunkLoaders.end())
        return false;

    if (entry->second.erase(loaderId) == 0)
        return false;

    if (!entry->second.empty())
        return false;

    mChunkLoaders.erase(entry);
    mUnloadQueue.insert(key);
    return true;
}

void Level::cancelChunkRequest(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    if (mChunkWorker == nullptr || !mChunkWorker->isRunning() || mPendingChunks.find(key) == mPendingChunks.end())
        return;

    // a ticking area or a global loader still wants it
    if (mChunkLoaders.find(key) != mChunkLoaders.end())
        return;

    // a /pregen run wants it: it is outside every player's radius by definition
    if (mPregenKeys.count(key) != 0)
        return;

    // another player still streams that chunk: their pending request is this one, shared in mPendingChunks
    if (mOwner != nullptr) {
        const int32_t radius = getViewDistance();
        for (const auto &entry: mOwner->getPlayers()) {
            const ServerPlayer &player = entry.second;
            if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || !player.isIn(*this))
                continue;

            const Vector3f position = player.getPosition();
            const int64_t playerX = (int64_t) std::floor(position.x) >> 4;
            const int64_t playerZ = (int64_t) std::floor(position.z) >> 4;
            const int64_t distanceX = playerX - chunkX;
            const int64_t distanceZ = playerZ - chunkZ;
            if (distanceX * distanceX + distanceZ * distanceZ <= (int64_t) radius * radius)
                return;
        }
    }

    mPendingChunks.erase(key);
    mChunkWorker->cancelPending(chunkX, chunkZ);
    WorldGenMetrics::addCancelledRequest();
}

namespace {
    // one a dimension: they share the storage of the world
    std::string pregenKeyOf(DimensionType dimension) {
        return "FalconPregen" + std::to_string((int32_t) dimension);
    }
}

bool Level::startPregen(int32_t centerChunkX, int32_t centerChunkZ, int32_t radius, int32_t limit) {
    if (mChunkWorker == nullptr || !mChunkWorker->isRunning())
        return false;

    mPregenCenterX = centerChunkX;
    mPregenCenterZ = centerChunkZ;
    mPregenRadius = std::clamp(radius, 1, MAX_PREGEN_RADIUS);
    mPregenRing = 0;
    mPregenIndex = 0;
    mPregenRequested = 0;
    mPregenTotal = pregenChunksWithin(mPregenRadius);
    mPregenLimit = std::clamp(limit, 0, MAX_PREGEN_LIMIT);
    mPregenCredit = 0.0;
    mPregenSamples.clear();
    mPregenActive = true;
    _savePregen();
    return true;
}

uint32_t Level::pregenChunksWithin(int32_t radius) {
    const uint32_t side = (uint32_t) radius * 2 + 1;
    return side * side;
}

void Level::_savePregen() {
    if (!mPregenActive || !mStorage.isOpen())
        return;

    // a chunk still with a worker is lost when the server stops: the next start takes it again
    uint32_t done = mPregenRequested;
    for (const auto &[key, place]: mPregenKeys)
        done = std::min(done, place);

    Tag data = Tag::ofCompound();
    data.putInt("X", mPregenCenterX);
    data.putInt("Z", mPregenCenterZ);
    data.putInt("Radius", mPregenRadius);
    data.putInt("Done", (int32_t) done);
    data.putInt("Limit", mPregenLimit);
    mStorage.saveSavedData(pregenKeyOf(mDimension), data);
}

void Level::_forgetPregen() {
    if (mStorage.isOpen())
        mStorage.saveSavedData(pregenKeyOf(mDimension), Tag::ofCompound());
}

void Level::_resumePregen() {
    Tag data;
    if (mPregenActive || !mStorage.isOpen() || !mStorage.loadSavedData(pregenKeyOf(mDimension), data))
        return;
    const int32_t radius = data.getInt("Radius", 0);
    const uint32_t done = (uint32_t) std::max(0, data.getInt("Done", 0));
    if (radius < 1 || radius > MAX_PREGEN_RADIUS || done >= pregenChunksWithin(radius))
        return;

    const int32_t centerX = data.getInt("X", 0);
    const int32_t centerZ = data.getInt("Z", 0);
    mPregenCenterX = centerX;
    mPregenCenterZ = centerZ;
    mPregenRadius = radius;
    mPregenTotal = pregenChunksWithin(radius);
    mPregenLimit = std::clamp(data.getInt("Limit", 0), 0, MAX_PREGEN_LIMIT);
    mPregenCredit = 0.0;
    mPregenSamples.clear();
    mPregenRequested = done;
    mPregenRing = 0;
    while (pregenChunksWithin(mPregenRing) <= done)
        ++mPregenRing;
    mPregenIndex = (int32_t) (mPregenRing == 0 ? 0 : done - pregenChunksWithin(mPregenRing - 1));
    mPregenActive = true;
    LOG_INFO(LogAreaID::Server, "Pre-generation of %s goes on at %u/%u chunks", mName.c_str(), mPregenRequested,
             mPregenTotal);
}

void Level::stopPregen() {
    if (!mPregenActive)
        return;

    mPregenActive = false;
    // requests in flight stay protected until cancelled here
    for (const auto &[key, place]: mPregenKeys) {
        const int32_t chunkX = (int32_t) (key >> 32);
        const int32_t chunkZ = (int32_t) (key & 0xffffffff);
        mPendingChunks.erase(key);
        if (mChunkWorker != nullptr)
            mChunkWorker->cancelPending(chunkX, chunkZ);
    }
    mPregenKeys.clear();
    _forgetPregen();
}

// one ring position: side first, offset within the side second
static void pregenPosition(int32_t ring, int32_t index, int32_t centerX, int32_t centerZ, int32_t &chunkX,
                           int32_t &chunkZ) {
    if (ring == 0) {
        chunkX = centerX;
        chunkZ = centerZ;
        return;
    }

    const int32_t side = index / (2 * ring);
    const int32_t offset = index % (2 * ring);
    switch (side) {
        case 0:
            chunkX = centerX - ring + offset;
            chunkZ = centerZ - ring;
            break;
        case 1:
            chunkX = centerX + ring;
            chunkZ = centerZ - ring + offset;
            break;
        case 2:
            chunkX = centerX + ring - offset;
            chunkZ = centerZ + ring;
            break;
        default:
            chunkX = centerX - ring;
            chunkZ = centerZ + ring - offset;
            break;
    }
}

double Level::getPregenRate() const {
    if (mPregenSamples.size() < 3)
        return 0.0;

    const PregenSample &first = mPregenSamples.front();
    const PregenSample &last = mPregenSamples.back();
    return (double) (last.mDone - first.mDone) / std::chrono::duration<double>(last.mTime - first.mTime).count();
}

void Level::_measurePregen() {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (mPregenSamples.empty()) {
        mPregenCreditTime = now;
        mPregenSamples.push_back({now, getPregenDone()});
        return;
    }

    // a server held up does not catch up all at once afterwards
    const double elapsed = std::chrono::duration<double>(now - mPregenCreditTime).count();
    mPregenCreditTime = now;
    mPregenCredit = std::min(mPregenCredit + elapsed * mPregenLimit, std::max(1.0, mPregenLimit / 10.0));

    if (now - mPregenSamples.back().mTime < std::chrono::seconds(1))
        return;
    mPregenSamples.push_back({now, getPregenDone()});
    if (mPregenSamples.size() > 31)
        mPregenSamples.pop_front();
}

void Level::_tickPregen() {
    if (!mPregenActive)
        return;

    _measurePregen();

    // only while nobody waits: a completed result not yet inserted, or a non-pregen request pending
    if (!mCompletedChunks.empty() || mPendingChunks.size() != mPregenKeys.size())
        return;

    if (mChunkWorker == nullptr || !mChunkWorker->isRunning()
        || mChunkWorker->getOutstandingGenerationCount() >= ChunkWorkerLimits::outstandingGeneration(*mGenerator) / 2)
        return;

    // chunks can come faster than they are saved and unloaded: the memory they wait in is bounded
    if (mChunks.size() > mChunkLoaders.size() + MAX_PREGEN_RESIDENT)
        return;

    // half the generation credits at most, a few starts per tick
    for (int issued = 0; issued < 16;) {
        if (mPregenRing > mPregenRadius) {
            // the last ones are still with the workers: the run ends once they are in
            if (!mPregenKeys.empty())
                return;
            mPregenActive = false;
            _forgetPregen();
            LOG_INFO(LogAreaID::Server, "Pre-generation of %s finished: %u chunks", mName.c_str(), mPregenTotal);
            return;
        }

        int32_t chunkX = 0;
        int32_t chunkZ = 0;
        pregenPosition(mPregenRing, mPregenIndex, mPregenCenterX, mPregenCenterZ, chunkX, chunkZ);
        const int64_t key = _packChunk(chunkX, chunkZ);
        if (mPendingChunks.count(key) == 0) {
            if (mPregenLimit > 0 && mPregenCredit < 1.0)
                return;

            // the workers are full: this chunk again next tick
            const bool resident = requestChunkAsync(chunkX, chunkZ);
            const bool requested = mPendingChunks.count(key) != 0;
            if (!resident && !requested)
                return;

            // a resident chunk leaves no request to protect
            if (requested)
                mPregenKeys.emplace(key, mPregenRequested);
            mPregenCredit -= 1.0;
            issued++;
        }

        mPregenRequested++;
        if (++mPregenIndex >= (mPregenRing == 0 ? 1 : 8 * mPregenRing)) {
            mPregenIndex = 0;
            mPregenRing++;
        }
    }
}

void Level::unregisterAllChunkLoaders(uint64_t loaderId) {
    for (auto entry = mChunkLoaders.begin(); entry != mChunkLoaders.end();) {
        if (entry->second.erase(loaderId) == 0 || !entry->second.empty()) {
            ++entry;
            continue;
        }

        mUnloadQueue.insert(entry->first);
        entry = mChunkLoaders.erase(entry);
    }
}

void Level::releaseChunkIfUnused(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    if (mChunkLoaders.find(key) == mChunkLoaders.end() && mChunks.find(key) != mChunks.end())
        mUnloadQueue.insert(key);
}

// resident without a loader (synchronous getChunk(), async load finished after the player moved on):
// nothing queues them for unload; collected after two sweeps loaderless and outside ticking columns
void Level::_sweepOrphanChunks() {
    std::unordered_set<int64_t> orphans;

    for (const auto &entry: mChunks) {
        const int64_t key = entry.first;
        if (mChunkLoaders.find(key) != mChunkLoaders.end() || mPendingChunks.find(key) != mPendingChunks.end()
            || mActiveColumns.find(key) != mActiveColumns.end() || mOccupiedColumns.find(key) != mOccupiedColumns.end())
            continue;

        if (mOrphanCandidates.find(key) != mOrphanCandidates.end())
            mUnloadQueue.insert(key);
        else
            orphans.insert(key);
    }

    mOrphanCandidates.swap(orphans);
}

void Level::setOccupiedColumns(std::unordered_set<int64_t> columns) {
    mOccupiedColumns = std::move(columns);
}

// eight populated neighbours: no more spilled blocks, content final; saved once generation goes quiet,
// fresh terrain hits disk before the auto-save without competing with players waiting for terrain
void Level::_queueCompletedSaves(int32_t chunkX, int32_t chunkZ) {
    if (!mStorage.isOpen() || mChunkWorker == nullptr || !mChunkWorker->isRunning())
        return;

    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz) {
            const int32_t x = chunkX + dx;
            const int32_t z = chunkZ + dz;
            bool complete = isChunkPopulated(x, z);
            for (int32_t nx = -1; nx <= 1 && complete; ++nx) {
                for (int32_t nz = -1; nz <= 1 && complete; ++nz)
                    complete = isChunkPopulated(x + nx, z + nz);
            }

            if (complete)
                mIdleSaves.push_back(_packChunk(x, z));
        }
    }
}

void Level::processDeferredSaves() {
    _flushEntityErasures(false);

    // unapplied spilled blocks could still be parked next to a chunk saved now
    const bool generationIdle = mChunkWorker != nullptr && mChunkWorker->getOutstandingGenerationCount() == 0
                                && mPendingChunks.empty() && mCompletedChunks.empty() && mIncomingChanges.empty();
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + DEFERRED_SAVE_BUDGET;
    while ((!mDeferredSaves.empty() || (generationIdle && !mIdleSaves.empty()))
           && std::chrono::steady_clock::now() < deadline && mChunkWorker != nullptr
           && mChunkWorker->getPendingSaveCount() < MAX_QUEUED_BACKGROUND_SAVES) {
        std::deque<int64_t> &queue = mDeferredSaves.empty() ? mIdleSaves : mDeferredSaves;
        const int64_t key = queue.front();
        queue.pop_front();

        auto chunk = mChunks.find(key);
        if (chunk == mChunks.end() || mChunkWorker == nullptr || !mChunkWorker->isRunning())
            continue;
        _syncPendingTicks(chunk->second);
        if (!chunk->second.isDirty() && !mChunkWorker->hasFailedSave(chunk->second.getX(), chunk->second.getZ()))
            continue;
        // idle save waits for its spill into absent neighbours to reach storage: no crash with half its trees;
        // spill into a resident neighbour is written with it, else the generation frontier is written twice
        if (&queue == &mIdleSaves && !_persistSpillAround(chunk->second.getX(), chunk->second.getZ())) {
            mIdleSaves.push_front(key);
            break;
        }

        std::unique_ptr<LevelChunk> copy(new LevelChunk(chunk->second));
        copy->invalidateNetworkCaches();
        mChunkWorker->requestSave(std::move(copy));
        chunk->second.clearDirty();
        _markChunkSaved(key);
    }
}

void Level::packIdleChunks() {
    if (mPackCursor >= mPackKeys.size()) {
        mPackKeys.clear();
        mPackKeys.reserve(mChunks.size());
        for (const auto &entry: mChunks)
            mPackKeys.push_back(entry.first);
        mPackCursor = 0;
    }

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + PACK_BUDGET;
    for (size_t visited = 0; visited < MAX_PACK_VISITS_PER_TICK && mPackCursor < mPackKeys.size(); ++visited) {
        const int64_t key = mPackKeys[mPackCursor++];
        auto it = mChunks.find(key);
        if (it == mChunks.end() || it->second.isPacked())
            continue;

        // read since the last pass: another pass before packing
        LevelChunk &chunk = it->second;
        if (chunk.consumeAccessed() || !chunk.isPopulated() || mActiveColumns.count(key) != 0
            || mOccupiedColumns.count(key) != 0 || mPendingChunks.count(key) != 0)
            continue;

        chunk.pack();
        if (std::chrono::steady_clock::now() >= deadline)
            break;
    }
}

size_t Level::processChunkUnloads() {
    const size_t maxUnloads = mPregenActive ? MAX_PREGEN_UNLOADS_PER_TICK : MAX_CHUNK_UNLOADS_PER_TICK;
    if (++mUnloadSweepTicks >= (mPregenActive ? PREGEN_SWEEP_INTERVAL_TICKS : UNLOAD_SWEEP_INTERVAL_TICKS)) {
        mUnloadSweepTicks = 0;
        _sweepOrphanChunks();
    }

    if (mUnloadQueue.empty())
        return 0;

    size_t unloaded = 0;
    size_t queuedSaves = 0;

    for (auto it = mUnloadQueue.begin();
         it != mUnloadQueue.end() && unloaded + queuedSaves < maxUnloads;) {
        const int64_t key = *it;

        if (mChunkLoaders.find(key) != mChunkLoaders.end() || mOccupiedColumns.find(key) != mOccupiedColumns.end()) {
            it = mUnloadQueue.erase(it);
            continue;
        }

        // keep the column while generation or a synchronous load notification still uses it
        if (mPendingChunks.find(key) != mPendingChunks.end() || _isNotifyingSynchronousChunk(key)) {
            ++it;
            continue;
        }

        auto chunk = mChunks.find(key);
        if (chunk == mChunks.end()) {
            it = mUnloadQueue.erase(it);
            continue;
        }

        // no free while a save is queued: a synchronous getChunk() would read the old version back; a failed
        // save keeps it resident
        if (mChunkWorker != nullptr && mChunkWorker->hasPendingSave(chunk->second.getX(), chunk->second.getZ())) {
            ++it;
            continue;
        }

        _syncPendingTicks(chunk->second);
        // saved by a worker from a copy, the tick never waits on storage; resident until it lands
        if (chunk->second.isDirty() && mStorage.isOpen() && mChunkWorker != nullptr && mChunkWorker->isRunning()) {
            std::unique_ptr<LevelChunk> copy(new LevelChunk(chunk->second));
            copy->invalidateNetworkCaches();
            mChunkWorker->requestSave(std::move(copy));
            chunk->second.clearDirty();
            _markChunkSaved(key);
            ++it;
            queuedSaves++;
            continue;
        }

        if (chunk->second.isDirty() && (!mStorage.isOpen() || !mStorage.saveChunk(chunk->second))) {
            it = mUnloadQueue.erase(it);
            continue;
        }
        if (chunk->second.isDirty())
            _markChunkSaved(key);

        const int32_t chunkX = chunk->second.getX();
        const int32_t chunkZ = chunk->second.getZ();
        _trackActiveChunk(key, nullptr);
        mChunks.erase(chunk);
        gChunkEpoch.fetch_add(1, std::memory_order_relaxed);
        _dropPendingTicks(chunkX, chunkZ);
        mRepopulatedChunks.erase(key);
        mOrphanCandidates.erase(key);
        it = mUnloadQueue.erase(it);
        unloaded++;
        emitChunkEvent(*this, &LevelAfterSignals::mChunkUnload, chunkX, chunkZ, false);
    }

    mUnloadedSinceTrim += unloaded;
    if (mUnloadQueue.empty() && mUnloadedSinceTrim >= HEAP_TRIM_UNLOAD_THRESHOLD) {
        mUnloadedSinceTrim = 0;
        releaseFreedHeap();
    }

    return unloaded;
}

void Level::releaseFreedHeap() {
    // the allocator keeps freed memory: RSS would stay at its peak after players leave or generation
    // stops copying chunks
#if defined(__linux__) && defined(__GLIBC__)
    try {
        static HeapTrimWorker worker;
        worker.request();
    } catch (const std::system_error &) {
        // trimming is optional: never fall back to synchronous allocator work
    }
#elif defined(__APPLE__)
    malloc_zone_pressure_relief(nullptr, 0);
#endif
}

bool Level::isChunkPopulated(int32_t chunkX, int32_t chunkZ) const {
    const auto it = mChunks.find(_packChunk(chunkX, chunkZ));
    return it != mChunks.end() && it->second.isPopulated();
}

bool Level::isChunkSaved(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    const auto cached = mSavedChunkCache.find(key);
    if (cached != mSavedChunkCache.end())
        return cached->second;

    // the game empties the whole cache rather than evicting single entries
    if (mSavedChunkCache.size() >= ClientSideGeneration::SAVED_CHUNK_CACHE_LIMIT)
        mSavedChunkCache.clear();

    const bool saved = mStorage.hasChunk(chunkX, chunkZ);
    mSavedChunkCache.emplace(key, saved);
    return saved;
}

bool Level::applyMapPixels(int64_t mapId, const std::vector<MapPixel> &pixels) {
    MapItemSavedData *map = getMapData(mapId);
    if (map == nullptr)
        return false;

    map->applyClientPixels(pixels);
    return true;
}

void Level::_saveLoadedMaps() {
    mMaps.saveDirty(mStorage);
    mMaps.unloadUnused();
}

void Level::_markChunkSaved(int64_t key) {
    // the game flags a chunk queued for saving so storage is read again
    mSavedChunkCache[key] = true;
}

bool Level::isNearStructure(const std::vector<const StructureFeature *> &features, int32_t chunkX, int32_t chunkZ) {
    if (features.empty() || mGenerator == nullptr)
        return false;

    return mStructureGuard.isNearStart(*mGenerator, features, chunkX, chunkZ);
}

Level::ChunkMemoGuard::~ChunkMemoGuard() {
    gChunkEpoch.fetch_add(1, std::memory_order_relaxed);
}

LevelChunk *Level::peekChunkPtr(int32_t chunkX, int32_t chunkZ) {
    const int64_t key = _packChunk(chunkX, chunkZ);
    ChunkMemo &memo = chunkMemo(key);
    const uint64_t epoch = gChunkEpoch.load(std::memory_order_relaxed);
    if (memo.mLevel == this && memo.mKey == key && memo.mEpoch == epoch)
        return memo.mChunk;

    auto it = mChunks.find(key);
    if (it == mChunks.end()) {
        // a structure's neighbour is bare terrain, private to this placement and discarded with it
        if (mStructureCentre == nullptr || mTerrainCache == nullptr
            || std::abs((int64_t) chunkX - mStructureCentre->getX()) > 1
            || std::abs((int64_t) chunkZ - mStructureCentre->getZ()) > 1)
            return nullptr;

        it = mChunks.emplace(key, mTerrainCache->terrain(chunkX, chunkZ)).first;
    }

    // only a chunk found is remembered: one that is missing may load at any time
    memo.mLevel = this;
    memo.mKey = key;
    memo.mChunk = &it->second;
    memo.mEpoch = epoch;
    return memo.mChunk;
}

int Level::getSkyLightAt(int32_t x, int32_t y, int32_t z) {
    LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4);
    if (chunk == nullptr)
        return 0;

    updateSkyLight();
    if (!chunk->hasSkyLight())
        LightSystem::computeSkyLight(*this, *chunk);

    return chunk->getSkyLight(x & 15, y, z & 15);
}

int Level::getBlockLightAt(int32_t x, int32_t y, int32_t z) {
    LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4);
    if (chunk == nullptr)
        return 0;

    return chunk->getBlockLight(x & 15, y, z & 15);
}

void Level::addBlockLightUpdate(int32_t x, int32_t y, int32_t z) {
    mBlockLightQueue.insert(LightSystem::packPosition(x, y, z));
}

void Level::updateBlockLight() {
    LightSystem::updateBlockLight(*this, mBlockLightQueue);
}

void Level::updateSkyLight() {
    LightSystem::updateSkyLight(*this, mSkyLightQueue);
}

int32_t Level::getHeightAt(int32_t x, int32_t z) {
    LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4);
    if (chunk == nullptr)
        return LevelChunk::MIN_Y;

    const int localX = x & 15;
    const int localZ = z & 15;

    if (!chunk->hasHeight(localX, localZ))
        LightSystem::updateHeightAt(*chunk, localX, localZ);

    return chunk->getHeight(localX, localZ);
}

int32_t Level::getAboveTopSolidBlock(int32_t x, int32_t y, int32_t z) {
    LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4);
    // the block source answers its height limit for a column it has no chunk for
    if (chunk == nullptr)
        return getMaxY() + 1;

    const int localX = x & 15;
    const int localZ = z & 15;
    const auto isLeaves = [](const BlockState &state) {
        const Block *block = VanillaBlocks::fromState(state);
        return block != nullptr && block->isLeaves();
    };

    int32_t current = std::min(y, getMaxY());
    if (getDimensionType() == DimensionType::Nether) {
        while (current > getMinY()) {
            const BlockState &state = chunk->getBlock(localX, current, localZ);
            if (isLeaves(state) || !BlockSupport::isSolid(state))
                break;
            --current;
        }
    }

    for (; current >= getMinY(); --current) {
        const BlockState &state = chunk->getBlock(localX, current, localZ);
        if (isLeaves(state))
            continue;
        if (BlockSupport::isSolid(state))
            return current + 1;
    }
    return getMinY();
}

void Level::updateSkyLightSubtracted() {
    mSkyLightSubtracted = LightSystem::calculateSkyLightSubtracted(*this);
}

bool Level::isColumnActive(int32_t chunkX, int32_t chunkZ) const {
    return mActiveColumns.find(_packChunk(chunkX, chunkZ)) != mActiveColumns.end();
}

void Level::_trackActiveChunk(int64_t column, const LevelChunk *chunk) {
    if (chunk == nullptr) {
        for (ChunkLoadNotification *notice = mChunkLoadNotification; notice != nullptr; notice = notice->mPrevious) {
            if (notice->mKey == column)
                notice->mRemoved = true;
        }
    }
    if (mActiveColumnOrder.empty())
        return;

    const auto position = std::lower_bound(mActiveColumnOrder.begin(), mActiveColumnOrder.end(), column, inViewOrder);
    if (position == mActiveColumnOrder.end() || *position != column)
        return;

    mActiveChunkOrder[(size_t) (position - mActiveColumnOrder.begin())] = chunk;
    if (chunk != nullptr && mDimension == DimensionType::Overworld && mOwner != nullptr && mStorage.isOpen())
        mNewlyResidentActiveColumns.push_back(column);
}

std::vector<int64_t> Level::takeNewlyResidentActiveColumns() {
    std::vector<int64_t> columns;
    columns.swap(mNewlyResidentActiveColumns);
    std::sort(columns.begin(), columns.end(), inViewOrder);
    return columns;
}

void Level::setActiveColumns(std::vector<int64_t> columns) {
    for (int64_t column: columns) {
        // updates due while inactive resume in the original activation order
        if (mActiveColumns.insert(column).second)
            mBlockUpdates.activateColumn((int32_t) (column >> 32), (int32_t) (column & 0xffffffff));
    }
    // signed z first, then signed x: flip x's sign bit for the unsigned low half of the sort key
    for (int64_t &column: columns)
        column = (int64_t) (std::rotl((uint64_t) column, 32) ^ 0x80000000u);
    std::sort(columns.begin(), columns.end());
    columns.erase(std::unique(columns.begin(), columns.end()), columns.end());
    for (int64_t &column: columns)
        column = (int64_t) std::rotl((uint64_t) column ^ 0x80000000u, 32);

    std::vector<const LevelChunk *> chunks;
    chunks.reserve(columns.size());
    auto previous = mActiveColumnOrder.begin();
    const auto previousEnd = mActiveColumnOrder.end();
    for (int64_t column: columns) {
        while (previous != previousEnd && inViewOrder(*previous, column))
            mActiveColumns.erase(*previous++);
        if (previous != previousEnd && *previous == column) {
            chunks.push_back(mActiveChunkOrder[(size_t) (previous - mActiveColumnOrder.begin())]);
            ++previous;
            continue;
        }

        const auto resident = mChunks.find(column);
        chunks.push_back(resident == mChunks.end() ? nullptr : &resident->second);
    }
    while (previous != previousEnd)
        mActiveColumns.erase(*previous++);
    mActiveColumnOrder = std::move(columns);
    mActiveChunkOrder = std::move(chunks);
}

void Level::startWorkers(size_t threadCount) {
    if (mChunkWorker == nullptr)
        mChunkWorker.reset(new ChunkWorker(*mGenerator, mStorage));

    mChunkWorker->start(threadCount);
    _resumePregen();
}

bool Level::isChunkRequested(int32_t chunkX, int32_t chunkZ) const {
    return mPendingChunks.count(_packChunk(chunkX, chunkZ)) != 0;
}

bool Level::canRequestChunk() const {
    return mChunkWorker != nullptr && mChunkWorker->isRunning() && _generationBacklog() < MAX_GENERATION_BACKLOG
           && mCompletedChunks.size() < MAX_COMPLETED_BACKLOG
           && mChunkWorker->getOutstandingGenerationCount() < ChunkWorkerLimits::outstandingGeneration(*mGenerator);
}

bool Level::canRequestAhead() const {
    return canRequestChunk()
           && mChunkWorker->getOutstandingGenerationCount() < ChunkWorkerLimits::outstandingGeneration(*mGenerator) / 2;
}

bool Level::requestChunkAsync(int32_t chunkX, int32_t chunkZ, int32_t priority) {
    const int64_t key = _packChunk(chunkX, chunkZ);

    auto resident = mChunks.find(key);

    if (resident != mChunks.end() && resident->second.isPopulated())
        return true;

    if (mChunkWorker == nullptr || !mChunkWorker->isRunning())
        return false;

    _finishPendingChangeWrite(false);
    if (_generationBacklog() >= MAX_GENERATION_BACKLOG || mCompletedChunks.size() >= MAX_COMPLETED_BACKLOG
        || mChunkWorker->getOutstandingGenerationCount() >= ChunkWorkerLimits::outstandingGeneration(*mGenerator)
        || (mPendingChangeWrite.valid() && mPersistingChangeKeys.count(key) != 0))
        return false;

    if (!mPendingChunks.insert(key).second)
        return false;

    if (resident != mChunks.end()) {
        // the copy holds everything built so far
        mPopulatingEdits.erase(key);
        if (!mChunkWorker->requestPopulate(std::unique_ptr<LevelChunk>(new LevelChunk(resident->second))))
            mPendingChunks.erase(key);
        return false;
    }

    // spilled blocks travel with the load, applied on the worker: no replay on the main thread
    std::vector<GeneratedBlockChange> parked;
    const auto pending = mPendingBlockChanges.find(key);
    if (pending != mPendingBlockChanges.end())
        parked.swap(pending->second);
    const size_t parkedCount = parked.size();

    // squared chunk distance to the closest waiting player: the pop picks it before the view-distance edge
    if (mOwner != nullptr) {
        for (const auto &entry: mOwner->getPlayers()) {
            const ServerPlayer &player = entry.second;
            if (player.getLoginState() < ServerPlayer::LoginState::StartGameSent || !player.isIn(*this))
                continue;

            const Vector3f position = player.getPosition();
            const int64_t distanceX = ((int64_t) std::floor(position.x) >> 4) - chunkX;
            const int64_t distanceZ = ((int64_t) std::floor(position.z) >> 4) - chunkZ;
            const int64_t squared = distanceX * distanceX + distanceZ * distanceZ;
            if (squared < (int64_t) priority)
                priority = (int32_t) squared;
        }
    }

    if (!mChunkWorker->requestLoad(chunkX, chunkZ, parked, priority)) {
        mPendingChunks.erase(key);
        if (parkedCount != 0)
            pending->second.swap(parked);
        return false;
    }

    if (parkedCount != 0) {
        mPendingBlockChangeCount -= parkedCount;
        mPendingBlockChanges.erase(pending);
    }
    return false;
}

std::future<std::vector<Vector3i>> Level::requestSavedPortals(
        const Vector3i &origin, std::vector<std::pair<int32_t, int32_t>> columns) {
    if (mChunkWorker == nullptr)
        return {};
    return mChunkWorker->requestSavedPortals(origin, getMinY(), getMaxY(), std::move(columns));
}

void Level::_storeGeneratedContent(ChunkLoadResult &result) {
    if (mOwner == nullptr)
        return;

    if (!result.mBlockActors.empty() && mBlockActors.isChunkLoaded(result.mX, result.mZ))
        mBlockActors.addLoaded(result.mBlockActors, mOwner->getCodecContext());

    if (result.mEntities.empty() || !mStorage.isOpen())
        return;

    for (Tag &entity: result.mEntities)
        entity.putLong("UniqueID", mOwner->allocateActorUniqueId());

    const int64_t column = _packChunk(result.mX, result.mZ);
    const bool loaded = mOwner->getWorldOf(*this).getActorLoadedChunks(getDimensionType()).count(column) != 0;
    if (!SaveJournal::isWritingWorlds()) {
        mStorage.appendEntities(result.mX, result.mZ, result.mEntities);
    } else if (!loaded) {
        std::vector<Tag> &waiting = mWaitingEntities[column];
        waiting.insert(waiting.end(), result.mEntities.begin(), result.mEntities.end());
    }
    // in a loaded column they are saved with it from here
    if (loaded)
        mOwner->spawnStoredActors(*this, result.mEntities);
}

void Level::_storeWaitingEntities(bool wait) {
    if (mWaitingEntities.empty() || !mStorage.isOpen() || (!wait && SaveJournal::isWritingWorlds()))
        return;

    for (const auto &[column, entities]: mWaitingEntities)
        mStorage.appendEntities((int32_t) (column >> 32), (int32_t) (column & 0xffffffff), entities);
    mWaitingEntities.clear();
}

size_t Level::drainCompletedChunks() {
    _storeWaitingEntities(false);
    if (mChunkWorker == nullptr)
        return 0;

    // drain every tick: credits return at once, generation runs while results wait for an insert slot
    std::vector<ChunkLoadResult> results = mChunkWorker->drainCompleted();
    for (ChunkLoadResult &result: results)
        mCompletedChunks.push_back(std::move(result));

    if (mCompletedChunks.empty())
        return 0;

    size_t added = 0;
    const auto extraInsertDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
    const size_t burstLimit = ChunkWorkerLimits::outstandingGeneration(*mGenerator);

    // Keep the normal allowance and integrate one more batch when the results are cheap to install.
    // A populated result only replaces a still-unpopulated resident chunk, preserving later edits.
    while (!mCompletedChunks.empty() && added < burstLimit) {
        if (added >= MAX_CHUNK_INSERTS_PER_TICK && std::chrono::steady_clock::now() >= extraInsertDeadline)
            break;

        // a callback can drain the worker again: consume this result before publishing it
        ChunkLoadResult result = std::move(mCompletedChunks.front());
        mCompletedChunks.pop_front();
        const int64_t key = _packChunk(result.mX, result.mZ);
        mPendingChunks.erase(key);
        mPregenKeys.erase(key);
        std::vector<GeneratedBlockChange> edits;
        if (const auto kept = mPopulatingEdits.find(key); kept != mPopulatingEdits.end()) {
            edits = std::move(kept->second);
            mPopulatingEdits.erase(kept);
        }

        auto resident = mChunks.find(key);
        const bool canInsert = resident == mChunks.end();
        const bool canReplace = !canInsert && result.mReplacesResident && !resident->second.isPopulated();

        const bool installed = result.mChunk != nullptr && (canInsert || canReplace);
        const bool populated = installed && result.mChunk->isPopulated() && (canReplace || result.mGenerated);
        if (installed) {
            if (canInsert) {
                LevelChunk &inserted = mChunks.emplace(key, std::move(*result.mChunk)).first->second;
                _trackActiveChunk(key, &inserted);
                _loadPendingTicks(inserted);
            } else {
                resident->second = std::move(*result.mChunk);
                _loadPendingTicks(resident->second);
                mRepopulatedChunks.insert(key);
                _applyGeneratedChanges(edits);
            }

            added++;

            _refreshChunkShapes(result.mX, result.mZ);
            if (mOwner != nullptr) {
                if (const LevelChunk *chunk = peekChunkPtr(result.mX, result.mZ))
                    RedstoneSystem::onChunkLoaded(*mOwner, *this, *chunk);
            }
            _queueCompletedSaves(result.mX, result.mZ);
            _storeGeneratedContent(result);
        } else {
            // overtaken by a synchronous getChunk(), or discarded at shutdown: keep the spilled blocks it carried
            _restoreSpilledChanges(key, std::move(result.mSpilledChanges));
        }

        _replayPendingChanges(key);
        if (installed && canInsert && isChunkResident(result.mX, result.mZ))
            _notifyChunkLoad(result.mX, result.mZ, result.mGenerated, populated, ChunkLoadPath::Asynchronous);
        else if (populated && isChunkPopulated(result.mX, result.mZ))
            emitChunkEvent(*this, &LevelAfterSignals::mChunkPopulate, result.mX, result.mZ, true);
    }

    return added;
}

std::string Level::getChunkData(int32_t chunkX, int32_t chunkZ, const BlockNetworkIdMap *blockIds) {
    // encoding is cheap next to caching sections for every loaded chunk; most have a single viewer: nothing
    // kept once sent
    LevelChunk &chunk = getChunk(chunkX, chunkZ);
    std::string data = chunk.encodeNetwork(blockIds);
    chunk.invalidateNetworkCaches();
    return data;
}

int Level::getChunkSubChunkCount(int32_t chunkX, int32_t chunkZ) {
    return getChunk(chunkX, chunkZ).getNetworkSubChunkCount();
}

int32_t Level::getBlock(int32_t x, int32_t y, int32_t z) {
    return getChunk(x >> 4, z >> 4).getBlock(x & 15, y, z & 15).getHash();
}

BlockState Level::getBlockState(int32_t x, int32_t y, int32_t z) {
    return getChunk(x >> 4, z >> 4).getBlock(x & 15, y, z & 15);
}

bool Level::peekBlockState(int32_t x, int32_t y, int32_t z, BlockState &out) {
    const BlockState *state = peekBlockPtr(x, y, z);
    if (state == nullptr)
        return false;

    out = *state;
    return true;
}

const BlockState *Level::peekBlockPtr(int32_t x, int32_t y, int32_t z, int layer) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return nullptr;

    const LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4);
    if (chunk == nullptr)
        return nullptr;

    return &chunk->getBlock(x & 15, y, z & 15, layer);
}

bool Level::isSolidAt(int32_t x, int32_t y, int32_t z) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return false;

    return isSolid(getChunk(x >> 4, z >> 4).getBlock(x & 15, y, z & 15));
}

bool Level::isSolid(const BlockState &state) {
    if (state.mName == BlockNames::AIR)
        return false;

    const BlockData *data = BlockDataTable::find(state.mName.c_str());
    if (data == nullptr) {
        // a pack block without a collision box, such as a crop, lets the farmland under it live
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(state.mName);
        return custom == nullptr || custom->traitsOf(state.getHash()).mCollision.mEnabled;
    }

    return data->mSolid;
}

namespace {
    // a liquid has no block class shaping it per actor or place: what the table says of the state holds everywhere
    bool isShapelessLiquid(const BlockState *state) {
        static std::unordered_map<const BlockState *, bool> known;
        auto found = known.find(state);
        if (found == known.end())
            found = known.emplace(state, !BlockShape::hasCollision(*state)
                                                 && BlockShape::getRelativeShape(*state).isEmpty())
                            .first;
        return found->second;
    }
}

namespace {
    const int32_t FREE_CHECK_CHUNKS = 12;

    bool mayHaveShape(const BlockState &state) {
        if (state.mName == BlockNames::AIR)
            return false;
        return !(LiquidView(state).isLiquid() && !BlockShape::hasCollision(state)
                 && BlockShape::getRelativeShape(state).isEmpty());
    }
}

void Level::beginSkyLightBatch() {
    if (mSkyLightBatches++ == 0)
        mBatchLight = true;
}

void Level::endSkyLightBatch() {
    if (mSkyLightBatches == 0 || --mSkyLightBatches != 0)
        return;

    mBatchLight = false;
    _flushLightBatch();
}

bool Level::isFreeOfColliders(const AxisAlignedBB &area, const Actor *actor) {
    const int32_t minChunkX = (int32_t) std::floor(area.mMinX) >> 4;
    const int32_t maxChunkX = (int32_t) std::floor(area.mMaxX) >> 4;
    const int32_t minChunkZ = (int32_t) std::floor(area.mMinZ) >> 4;
    const int32_t maxChunkZ = (int32_t) std::floor(area.mMaxZ) >> 4;
    // a move across many chunks is cheaper to walk than to ask about section by section
    if ((maxChunkX - minChunkX + 1) * (maxChunkZ - minChunkZ + 1) > FREE_CHECK_CHUNKS)
        return false;

    const int32_t minY = std::max((int32_t) std::floor(area.mMinY) - 1, LevelChunk::MIN_Y);
    const int32_t maxY = std::min((int32_t) std::floor(area.mMaxY), LevelChunk::MAX_Y);
    if (minY <= maxY) {
        for (int32_t chunkX = minChunkX; chunkX <= maxChunkX; ++chunkX) {
            for (int32_t chunkZ = minChunkZ; chunkZ <= maxChunkZ; ++chunkZ) {
                const LevelChunk *chunk = peekChunkPtr(chunkX, chunkZ);
                if (chunk == nullptr)
                    continue;
                for (int section = LevelChunk::subChunkIndexFor(minY); section <= LevelChunk::subChunkIndexFor(maxY);
                     ++section) {
                    if (chunk->getSubChunk(section).paletteMatches(SubChunk::PaletteQuery::Shaped, mayHaveShape))
                        return false;
                }
            }
        }
    }

    bool free = true;
    if (mOwner != nullptr) {
        mOwner->forEachCollidableActor([&](ServerActor &other) {
            if (&other != actor && other.isIn(*this))
                free = false;
        });
    }
    return free;
}

std::vector<AxisAlignedBB> Level::getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor,
                                                    const ShownBlocks *shown) {
    std::vector<AxisAlignedBB> boxes;
    getCollisionBoxes(area, actor, boxes, shown);
    return boxes;
}

void Level::getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor, std::vector<AxisAlignedBB> &boxes,
                              const ShownBlocks *shown) {
    boxes.clear();
    const BlockState *passable = nullptr;
    const BlockShape::Neighbours neighbours = [this, shown](int32_t x, int32_t y, int32_t z) {
        const BlockState *state = shown == nullptr ? nullptr : shown->find(x, y, z);
        return state != nullptr ? state : peekBlockPtr(x, y, z);
    };
    const int32_t minX = (int32_t) std::floor(area.mMinX);
    const int32_t minY = std::max((int32_t) std::floor(area.mMinY) - 1, LevelChunk::MIN_Y);
    const int32_t minZ = (int32_t) std::floor(area.mMinZ);
    const int32_t maxX = (int32_t) std::floor(area.mMaxX);
    const int32_t maxY = std::min((int32_t) std::floor(area.mMaxY), LevelChunk::MAX_Y);
    const int32_t maxZ = (int32_t) std::floor(area.mMaxZ);

    static const BlockState *const air = SubChunk::intern(BlockState());
    // a long move crosses few chunks: each is looked up once, not once a block
    const LevelChunk *chunk = nullptr;
    int32_t chunkX = 0;
    int32_t chunkZ = 0;
    bool haveChunk = false;
    for (int32_t x = minX; x <= maxX; ++x) {
        for (int32_t z = minZ; z <= maxZ; ++z) {
            if (!haveChunk || chunkX != (x >> 4) || chunkZ != (z >> 4)) {
                chunkX = x >> 4;
                chunkZ = z >> 4;
                chunk = peekChunkPtr(chunkX, chunkZ);
                haveChunk = true;
            }
            if (chunk == nullptr)
                continue;

            for (int32_t y = minY; y <= maxY; ++y) {
                // a long move through the sky or the sea: sections holding nothing with a shape are stepped over;
                // a shown block may stand in one of them
                if (shown == nullptr && (((y - LevelChunk::MIN_Y) & 15) == 0 || y == minY)) {
                    while (y <= maxY
                           && !chunk->getSubChunk(LevelChunk::subChunkIndexFor(y))
                                       .paletteMatches(SubChunk::PaletteQuery::Shaped, mayHaveShape))
                        y = (y | 15) + 1;
                    if (y > maxY)
                        break;
                }

                const BlockState *state = shown == nullptr ? nullptr : shown->find(x, y, z);
                if (state == nullptr)
                    state = &chunk->getBlock(x & 15, y, z & 15);
                if (state == air || state == passable || state->mName == BlockNames::AIR)
                    continue;

                // a move through water crosses the same shapeless state block after block: asked once
                if (LiquidView(*state).isLiquid() && isShapelessLiquid(state)) {
                    passable = state;
                    continue;
                }

                const size_t first = boxes.size();
                BlockShape::appendShapesAt(*state, x, y, z, actor, neighbours, boxes);
                // only the boxes the area touches
                boxes.erase(std::remove_if(boxes.begin() + (std::ptrdiff_t) first, boxes.end(),
                                           [&area](const AxisAlignedBB &box) { return !box.intersectsWith(area); }),
                            boxes.end());
            }
        }
    }

    appendCollidableActorBoxes(area, actor, boxes);
}

void Level::appendCollidableActorBoxes(const AxisAlignedBB &area, const Actor *actor,
                                       std::vector<AxisAlignedBB> &out) {
    // a mob with minecraft:is_collidable carries actor flag 121: others stand on it like a block
    if (mOwner != nullptr) {
        mOwner->forEachCollidableActor([&](ServerActor &other) {
            if (&other == actor || !other.isIn(*this) || !other.getFlags().get(ActorFlag::Collidable))
                return;
            if (actor != nullptr && actor->getVehicleId() == other.getUniqueId())
                return;
            const AxisAlignedBB shape = ActorPushSystem::boundingBoxOf(other);
            if (shape.intersectsWith(area))
                out.push_back(shape);
        });
    }
}

void Level::setBlockState(int32_t x, int32_t y, int32_t z, const BlockState &state) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return;

    LevelChunk &chunk = getChunk(x >> 4, z >> 4);
    if (chunk.getBlock(x & 15, y, z & 15) == state)
        return;

    // interned: still the old block once the chunk holds the new one
    const BlockState &previous = chunk.getBlock(x & 15, y, z & 15);
    chunk.setBlock(x & 15, y, z & 15, state);
    _keepWhilePopulating(chunk, x, y, z, 0);
    ++mBlockRevision;
    if (previous.mName != state.mName) {
        mBlockActors.onBlockReplaced(Vector3i(x, y, z));
        removeForeignBlockActor(Vector3i(x, y, z), state, true);
    }
    if (mOwner != nullptr && CustomContentRegistry::getInstance().hasNeighborListeners())
        _recordNeighborChange(x, y, z, previous, state);
    addBlockLightUpdate(x, y, z);
    // a lamp or dust that only changes power stops as much sky light as before
    if (BlockLightProperties::passage(BlockLightProperties::packed(previous))
        != BlockLightProperties::passage(BlockLightProperties::packed(chunk.getBlock(x & 15, y, z & 15)))) {
        if (chunk.hasSkyLight())
            mSkyLightQueue.mBlocks.insert(LightSystem::packPosition(x, y, z));
        if (mBatchLight)
            mBatchedLightColumns.insert(((int64_t) x << 32) | (uint32_t) z);
        else
            LightSystem::relightColumn(chunk, x & 15, z & 15, mSkyLightQueue);
    }
    if (mBlockWatcher)
        mBlockWatcher(x, y, z);

    mLiquidPhysics.onBlockChanged(Vector3i(x, y, z), 0, previous);
    if (mOwner != nullptr)
        RedstoneSystem::onBlockChanged(*this, Vector3i(x, y, z), previous, state);
}

void Level::removeForeignBlockActor(const Vector3i &position, const BlockState &state, bool identifierChanged) {
    BlockActor *actor = mBlockActors.find(position);
    if (actor == nullptr)
        return;
    const Block *block = VanillaBlocks::fromState(state);
    const char *carried = block == nullptr ? nullptr : block->getBlockActorId();
    if (carried != nullptr && std::strcmp(carried, actor->getBlockActorId()) == 0)
        return;
    // pack blocks share the actor type, but changing identifiers starts a new actor
    if (!identifierChanged && dynamic_cast<DataDrivenBlockActor *>(actor) != nullptr
        && CustomContentRegistry::getInstance().isCustomBlock(state.mName))
        return;
    mBlockActors.remove(position);
}

BlockState Level::getBlockStateAtLayer(int32_t x, int32_t y, int32_t z, int layer) {
    if (layer <= 0)
        return getBlockState(x, y, z);

    return getChunk(x >> 4, z >> 4).getBlock(x & 15, y, z & 15, layer);
}

void Level::setBlockStateAtLayer(int32_t x, int32_t y, int32_t z, int layer, const BlockState &state) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return;

    if (layer <= 0) {
        setBlockState(x, y, z, state);
        return;
    }

    LevelChunk &chunk = getChunk(x >> 4, z >> 4);
    if (chunk.getBlock(x & 15, y, z & 15, layer) == state)
        return;

    const BlockState &previous = chunk.getBlock(x & 15, y, z & 15, layer);
    chunk.setBlock(x & 15, y, z & 15, layer, state);
    _keepWhilePopulating(chunk, x, y, z, layer);
    ++mBlockRevision;
    mLiquidPhysics.onBlockChanged(Vector3i(x, y, z), layer, previous);
    if (mBlockWatcher)
        mBlockWatcher(x, y, z);
}

LiquidInfo Level::getLiquidInfo(int32_t x, int32_t y, int32_t z, const ShownBlocks *shown) {
    return mLiquidPhysics.getLiquidInfo(x, y, z, shown);
}

Vector3f Level::getLiquidFlowVector(const Vector3i &position, const ShownBlocks *shown) {
    return mLiquidPhysics.getFlowVector(position, shown);
}

void Level::scheduleFluidTick(const Vector3i &position, int64_t delay) {
    mLiquidPhysics.schedule(position, delay);
}

void Level::tick() {
    _tickPregen();
    updateBlockLight();
    updateSkyLight();

    mBatchLight = true;
    mLiquidPhysics.tick(++mLiquidTick, mActiveColumnOrder);
    mBatchLight = false;
    _flushLightBatch();
}

void Level::_flushLightBatch() {
    for (const int64_t column: mBatchedLightColumns) {
        const int32_t x = (int32_t) (column >> 32);
        const int32_t z = (int32_t) (column & 0xffffffff);
        if (LevelChunk *chunk = peekChunkPtr(x >> 4, z >> 4))
            LightSystem::relightColumn(*chunk, x & 15, z & 15, mSkyLightQueue);
    }
    mBatchedLightColumns.clear();
}

void Level::scheduleBlockUpdate(const Vector3i &position, int64_t delay) {
    scheduleUpdate(position, delay);
}

bool Level::canRainAt(int32_t x, int32_t z) {
    const int32_t biomeId = (int32_t) getChunk(x >> 4, z >> 4).getColumnBiome(x & 15, z & 15);
    const ClimateAttributes *climate = ClimateAttributes::getForBiome(biomeId);
    if (climate == nullptr)
        return true;

    return climate->mRain && climate->mDownfall > 0.0f;
}

bool Level::isHumidAt(int32_t x, int32_t z) {
    const int32_t biomeId = (int32_t) getChunk(x >> 4, z >> 4).getColumnBiome(x & 15, z & 15);
    const ClimateAttributes *climate = ClimateAttributes::getForBiome(biomeId);
    return climate != nullptr && climate->mDownfall > HUMID_DOWNFALL;
}

void Level::initializeWeather() {
    static std::mt19937 generator{std::random_device{}()};
    std::uniform_int_distribution<int32_t> clearDuration(0, 167999);

    mStorage.loadWeather(mRaining, mRainTime, mThundering, mThunderTime);

    if (mRainTime <= 0)
        mRainTime = clearDuration(generator) + 12000;
    if (mThunderTime <= 0)
        mThunderTime = clearDuration(generator) + 12000;
    mRainLevel = mRaining ? 1.0f : 0.0f;
    mLightningLevel = mThundering ? 1.0f : 0.0f;
}

void Level::tickWeatherLevels() {
    const auto approach = [](float level, float target) {
        const float next = target >= level ? std::min(level + 0.01f, target) : std::max(level - 0.01f, target);
        return std::clamp(next, 0.0f, 1.0f);
    };
    mLightningLevel = approach(mLightningLevel, mThundering ? 1.0f : 0.0f);
    mRainLevel = approach(mRainLevel, mRaining ? 1.0f : 0.0f);
}

void Level::saveWeather() {
    mStorage.saveWeather(mRaining, mRainTime, mThundering, mThunderTime);
}

void Level::initializeGameRules() {
    Tag stored = Tag::ofCompound();
    if (mStorage.loadGameRules(stored))
        mGameRules.load(stored);
}

void Level::saveGameRules() {
    mStorage.saveGameRules(mGameRules.save());
}

std::vector<Level::FluidChange> Level::consumeFluidChanges() {
    return mLiquidPhysics.consumeChanges();
}

std::vector<Level::ChunkPosition> Level::getChunksAround(int32_t centerChunkX, int32_t centerChunkZ) const {
    std::vector<ChunkPosition> chunks;

    const int64_t radiusSquared = (int64_t) mViewDistance * mViewDistance;

    for (int32_t x = -mViewDistance; x <= mViewDistance; x++) {
        for (int32_t z = -mViewDistance; z <= mViewDistance; z++) {
            if ((int64_t) x * x + (int64_t) z * z > radiusSquared)
                continue;

            chunks.push_back(ChunkPosition{centerChunkX + x, centerChunkZ + z});
        }
    }

    std::sort(chunks.begin(), chunks.end(),
              [centerChunkX, centerChunkZ](const ChunkPosition &left, const ChunkPosition &right) {
                  const int64_t leftX = left.mX - centerChunkX;
                  const int64_t leftZ = left.mZ - centerChunkZ;
                  const int64_t rightX = right.mX - centerChunkX;
                  const int64_t rightZ = right.mZ - centerChunkZ;

                  return leftX * leftX + leftZ * leftZ < rightX * rightX + rightZ * rightZ;
              });

    return chunks;
}

#pragma once

#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "World/Level/BaseGameVersion.h"
#include "World/Level/BlockUpdateScheduler.h"
#include "World/Level/BlockUpdateType.h"
#include "World/Level/ClientSideGeneration.h"
#include "World/Level/DrySpawn.h"
#include "World/Level/Map/MapDataManager.h"
#include "World/Level/Chunk/GeneratedBlockChange.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/GameRules.h"
#include "World/Level/LightSystem.h"
#include "World/Level/NamedTickQueue.h"
#include "World/Level/NeighborChangeQueue.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Village/PoiManager.h"
#include "World/Village/VillageManager.h"

#include <entt/entity/fwd.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class Actor;
class GameEvent;
class Packet;
class Particle;
class ServerNetworkHandler;
class ShownBlocks;
class TerrainCache;

// one dimension; main thread only: loading and generation go to a ChunkWorker, back via drainCompletedChunks()
class Level {
    friend class LevelPersistenceProbe;
    friend class Actor;

public:
    // ticks in a day
    static constexpr int64_t TICKS_PER_DAY = 24000;

    struct ChunkPosition {
        int32_t mX;
        int32_t mZ;
    };

    // standalone: the level owns its actor registry
    Level(const std::string &name, int viewDistance, int64_t seed = 0,
          DimensionType dimension = DimensionType::Overworld);

    // a world's level: its actors live in the world's registry, told apart by their DimensionTypeComponent
    Level(const std::string &name, int viewDistance, int64_t seed, DimensionType dimension,
          entt::registry &actorRegistry);

    ~Level();

    static std::unique_ptr<entt::registry> createActorRegistry();

    // the actors still in it keep their state and lose their entity; queued work sees the registry gone
    static void closeActorRegistry(entt::registry &registry);

    // whether this address holds a level now: plugins keep raw level handles past a world unload
    static bool exists(const Level *level);

    Level &operator=(Level &&other) noexcept;

    entt::registry &getActorRegistry() {
        return *mActorRegistry;
    }

    const entt::registry &getActorRegistry() const {
        return *mActorRegistry;
    }

    const std::string &getName() const {
        return mName;
    }

    int getViewDistance() const {
        return mViewDistance;
    }

    DimensionType getDimensionType() const {
        return mDimension;
    }

    uint32_t getWorldId() const {
        return mWorldId;
    }

    void setWorldId(uint32_t worldId) {
        mWorldId = worldId;
    }

    int getDimensionId() const {
        return Dimension::toId(mDimension);
    }

    int32_t getMinY() const {
        return Dimension::getMinY(mDimension);
    }

    int32_t getMaxY() const {
        return Dimension::getMaxY(mDimension);
    }

    bool hasSkyLight() const {
        return Dimension::hasSkyLight(mDimension);
    }

    void decorate(LevelChunk &chunk, std::vector<GeneratedBlockChange> *overflow);

    int64_t getTime() const {
        return mTime;
    }

    int64_t getDayTime() const {
        return mTime % TICKS_PER_DAY;
    }

    void setTime(int64_t time) {
        mTime = time < 0 ? 0 : time;
    }

    void addTime(int64_t time) {
        setTime(mTime + time);
    }

    bool isNight() const {
        return getDayTime() > 13184 && getDayTime() < 22800;
    }

    int64_t getWorldTick() const {
        return mWorldTick;
    }

    // rises with every block written, no two levels share a value; chunks that load or leave do not count
    uint64_t getBlockRevision() const {
        return mBlockRevision;
    }

    void tickTime() {
        ++mWorldTick;
        if (!mTimePaused && mGameRules.getBool("dodaylightcycle"))
            ++mTime;
    }

    // the day is the minecraft:overworld clock, paused with it
    void setTimePaused(bool paused) {
        mTimePaused = paused;
    }

    bool isRaining() const {
        return mRaining;
    }

    bool isThundering() const {
        return mRaining && mThundering;
    }

    int32_t getRainTime() const {
        return mRainTime;
    }

    int32_t getThunderTime() const {
        return mThunderTime;
    }

    void setRainTime(int32_t rainTime) {
        mRainTime = rainTime;
    }

    void setThunderTime(int32_t thunderTime) {
        mThunderTime = thunderTime;
    }

    void setRainingState(bool raining) {
        mRaining = raining;
    }

    void setThunderingState(bool thundering) {
        mThundering = thundering;
    }

    void initializeWeather();

    // each level moves 0.01 a tick toward its state, within [0, 1]
    void tickWeatherLevels();

    float getRainLevel() const {
        return mRainLevel;
    }

    float getLightningLevel() const {
        return mLightningLevel;
    }

    void saveWeather();

    using PacketBroadcaster = std::function<void(Level &, const Vector3f &, const Packet &)>;

    void setPacketBroadcaster(PacketBroadcaster broadcaster) {
        mPacketBroadcaster = std::move(broadcaster);
    }

    void addParticle(const Particle &particle);

    // listeners of the chunks within 16 blocks hear it now, each inside its own range
    void postGameEvent(const GameEvent &event, const Vector3f &position, Actor *source = nullptr,
                       const BlockState *block = nullptr);

    BlockActorStore &getBlockActors() {
        return mBlockActors;
    }

    // mobs spawned by a generating structure; the chunk worker stores them with the chunk
    void addGeneratedEntity(Tag entity) {
        mGeneratedEntities.push_back(std::move(entity));
    }

    std::vector<Tag> takeGeneratedEntities() {
        return std::exchange(mGeneratedEntities, std::vector<Tag>());
    }

    const BlockActorStore &getBlockActors() const {
        return mBlockActors;
    }

    GameRules &getGameRules() {
        return mRulesOwner == nullptr ? mGameRules : mRulesOwner->mGameRules;
    }

    const GameRules &getGameRules() const {
        return mRulesOwner == nullptr ? mGameRules : mRulesOwner->mGameRules;
    }

    // game rules belong to the world: Nether and End use the overworld ones
    void shareGameRulesWith(Level &overworld) {
        mRulesOwner = &overworld;
    }

    // the world's, kept by the overworld like its game rules
    const BaseGameVersion &getBaseGameVersion() const {
        return mRulesOwner == nullptr ? mBaseGameVersion : mRulesOwner->mBaseGameVersion;
    }

    // a state a block takes from its neighbours, as a repeater's lock or a scaffolding's bottom: from 1.26.60 its
    // change updates the neighbours, an older world only shows it
    bool derivedStatesUpdateNeighbours() const {
        return !getBaseGameVersion().isBefore(1, 26, 60);
    }

    void initializeGameRules();

    void saveGameRules();

    void saveLevelDat();

    bool canRainAt(int32_t x, int32_t z);

    // a biome so wet that fire burns faster and spreads less
    bool isHumidAt(int32_t x, int32_t z);

    bool openStorage(const std::string &worldsDirectory);

    bool attachStorage(Level &overworld);

    void saveAll(bool wait = false);

    uint64_t getSaveFailureCount() const {
        return mStorage.getWriteFailures();
    }

    void closeStorage();

    std::function<void()> storageCompactionTask() const {
        return mStorage.compactionTask();
    }

    bool isStorageWriteStalled() const {
        return mStorage.isWriteStalled();
    }

    bool isStorageOpen() const {
        return mStorage.isOpen();
    }

    bool saveEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &entities);

    // the entity and block entity writes in between go to the database as one write (LevelStorage::beginBatch())
    bool beginStorageBatch();

    bool commitStorageBatch(SaveTransaction *transaction = nullptr);
    void discardStorageBatch();

    bool appendEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &entities);

    std::vector<Tag> loadEntities(int32_t chunkX, int32_t chunkZ);

    void eraseEntity(int64_t uniqueId);

    // saved in an unloaded chunk
    bool hasStoredEntity(int64_t uniqueId) const;

    void saveTickingArea(const std::string &id, const Tag &area);

    void eraseTickingArea(const std::string &id);

    std::vector<std::pair<std::string, Tag>> loadTickingAreas();

    // wrapped: under a "data" compound, as SavedData stores it; world clocks store the tag itself
    bool saveSavedData(const std::string &key, const Tag &data, bool wrapped = true);

    bool loadSavedData(const std::string &key, Tag &data, bool wrapped = true);

    std::vector<std::pair<std::string, Tag>> loadSavedDataWithPrefix(const std::string &prefix) {
        return mStorage.loadSavedDataWithPrefix(prefix);
    }

    bool eraseSavedData(const std::string &key) {
        return mStorage.eraseSavedData(key);
    }

    bool hasSavedData(const std::string &key) {
        return mStorage.hasSavedData(key);
    }

    bool saveBlockEntities(int32_t chunkX, int32_t chunkZ, const std::vector<Tag> &blockEntities);

    std::vector<Tag> loadBlockEntities(int32_t chunkX, int32_t chunkZ);

    Vector3i getSpawnPosition() const;

    bool isWithinSpawnRadius(const Vector3i &position, int radius) const;

    bool isSpawnProtected(const Vector3i &position) const {
        return isWithinSpawnRadius(position, mSpawnProtectionRadius);
    }

    // before removing or replacing a block, check all its parts
    bool isSpawnProtected(const Vector3i &position, const BlockState &state);

    void setSpawnPosition(const Vector3i &position);

    Vector3f getSpawnPositionForPlayer();

    static constexpr int32_t UNSET_SPAWN_Y = 32767;

    static constexpr uint32_t DEFAULT_WORLD_START_COUNT = 0xFFFFFFFFu;

    uint32_t getWorldStartCount() const {
        return mWorldStartCount;
    }

    int32_t getMoonPhase() const;

    float getMoonBrightness() const;

    float getRegionalDifficulty(int32_t difficulty) const;

    // the world's Education Edition toggle, kept in level.dat as the game keeps it
    bool isEducationFeaturesEnabled() const {
        return mEducationFeaturesEnabled;
    }

    // level.dat's eduOffer: which Education Edition offer made the world, 0 for none
    int32_t getEducationOffer() const {
        return mEducationOffer;
    }

    bool isBonusChestPending() const {
        return mBonusChestEnabled && !mBonusChestSpawned;
    }

    bool hasBeenLoadedInCreative() const {
        return mLoadedInCreative;
    }

    void markBonusChestSpawned() {
        mBonusChestSpawned = true;
    }

    bool isStandable(int32_t x, int32_t y, int32_t z);

    Vector3i findSafeSpawn(const Vector3i &around);

    std::vector<ChunkPosition> getChunksAround(int32_t centerChunkX, int32_t centerChunkZ) const;

    LevelChunk &getChunk(int32_t chunkX, int32_t chunkZ);

    bool isChunkResident(int32_t chunkX, int32_t chunkZ) const;

    bool isChunkPopulated(int32_t chunkX, int32_t chunkZ) const;

    // the workers already hold a request for it
    bool isChunkRequested(int32_t chunkX, int32_t chunkZ) const;

    // whether the workers take one more chunk now
    bool canRequestChunk() const;

    /**
     * Whether storage holds the chunk. The answers are cached as the
     * game does, until the cache fills or storage is reopened; a chunk queued for saving counts as saved.
     */
    bool isChunkSaved(int32_t chunkX, int32_t chunkZ);

    /**
     * Whether a start of one of the structures may reach the chunk. Client side generation keeps such chunks on the
     * server when Falcon does not generate the structure exactly yet.
     */
    bool isNearStructure(const std::vector<const StructureFeature *> &features, int32_t chunkX, int32_t chunkZ);

    // false for an unknown map
    bool applyMapPixels(int64_t mapId, const std::vector<MapPixel> &pixels);

    // the world's maps, kept on the overworld whose database stores them; written by the next saveAll
    MapItemSavedData *getMapData(int64_t mapId) {
        return mMaps.getMap(&mStorage, mapId);
    }

    MapDataManager &getMaps() {
        return mMaps;
    }

    LevelStorage *getMapStorage() {
        return &mStorage;
    }

    void registerChunkLoader(uint64_t loaderId, int32_t chunkX, int32_t chunkZ);

    bool unregisterChunkLoader(uint64_t loaderId, int32_t chunkX, int32_t chunkZ);

    // drops the async request for the chunk unless another loader or streaming player still wants it
    void cancelChunkRequest(int32_t chunkX, int32_t chunkZ);

    void unregisterAllChunkLoaders(uint64_t loaderId);

    size_t processChunkUnloads();

    // a bounded number per call
    void processDeferredSaves();

    // a few per tick: populated chunks unread for a whole pass, with no simulating player or actor;
    // unpacked on the next read
    void packIdleChunks();

    // process-wide heap: one call covers every level
    static void releaseFreedHeap();

    // columns under actors stay resident: actors tick anywhere and read blocks with synchronous loads,
    // it would unload and load straight back
    void setOccupiedColumns(std::unordered_set<int64_t> columns);

    void releaseChunkIfUnused(int32_t chunkX, int32_t chunkZ);

    size_t getUnloadQueueSize() const {
        return mUnloadQueue.size();
    }

    LevelChunk *peekChunkPtr(int32_t chunkX, int32_t chunkZ);

    LevelChunk &generateTerrainChunk(int32_t chunkX, int32_t chunkZ);

    LevelChunk &insertChunk(LevelChunk chunk);

    LevelChunk extractChunk(int32_t chunkX, int32_t chunkZ);

    void dropChunk(int32_t chunkX, int32_t chunkZ);

    int getSkyLightAt(int32_t x, int32_t y, int32_t z);

    int getBlockLightAt(int32_t x, int32_t y, int32_t z);

    void addBlockLightUpdate(int32_t x, int32_t y, int32_t z);

    void updateBlockLight();

    void updateSkyLight();

    int32_t getHeightAt(int32_t x, int32_t z);

    // above the top solid block, without water or leaves;
    // Nether: skips the solid blocks at y first, a column under the ceiling finds the ground
    int32_t getAboveTopSolidBlock(int32_t x, int32_t y, int32_t z);

    int32_t getSkyLightSubtracted() const {
        return mSkyLightSubtracted;
    }

    void updateSkyLightSubtracted();

    // priority: squared chunk distance to a player on its way, those already here are counted anyway
    bool requestChunkAsync(int32_t chunkX, int32_t chunkZ, int32_t priority = INT32_MAX);

    // half the generation credits at most: the players already here keep the others
    bool canRequestAhead() const;

    // in chunks on each side of the centre: 65,552 blocks across
    static constexpr int32_t MAX_PREGEN_RADIUS = 2048;

    // the chunks of the square of that radius
    static uint32_t pregenChunksWithin(int32_t radius);

    // /pregen: walks a spiral out of the centre, a few chunks a tick and only while no player waits for one; a
    // chunk lands in the map and is saved by the unload pass. Goes on at the next start when the server stops
    // limit: chunks a second at most, 0 for as many as the workers give
    bool startPregen(int32_t centerChunkX, int32_t centerChunkZ, int32_t radius, int32_t limit = 0);

    static constexpr int32_t MAX_PREGEN_LIMIT = 1000;

    void stopPregen();

    // ends every generation queued or running: the workers only save from here on
    void finishGeneration();

    bool isPregenActive() const {
        return mPregenActive;
    }

    // chunks issued vs chunks the spiral covers
    uint32_t getPregenRequested() const {
        return mPregenRequested;
    }

    uint32_t getPregenTotal() const {
        return mPregenTotal;
    }

    // those that are in, without the ones still with a worker
    uint32_t getPregenDone() const {
        return mPregenRequested - (uint32_t) mPregenKeys.size();
    }

    int32_t getPregenLimit() const {
        return mPregenLimit;
    }

    // chunks a second over the last half minute, 0 until two seconds have passed
    double getPregenRate() const;

    std::future<std::vector<Vector3i>> requestSavedPortals(const Vector3i &origin,
                                                          std::vector<std::pair<int32_t, int32_t>> columns);

    size_t drainCompletedChunks();

    void startWorkers(size_t threadCount);

    const ChunkWorker *getChunkWorker() const {
        return mChunkWorker.get();
    }

    // cached per translation; main thread only: caches filled here, cleared on block changes without a lock
    std::string getChunkData(int32_t chunkX, int32_t chunkZ, const BlockNetworkIdMap *blockIds = nullptr);

    int getChunkSubChunkCount(int32_t chunkX, int32_t chunkZ);

    uint32_t getSubChunkCount() const {
        return LevelChunk::SUB_CHUNK_COUNT;
    }

    size_t getLoadedChunkCount() const {
        return mChunks.size();
    }

    size_t getBlockActorCount() const {
        return mBlockActors.size();
    }

    int32_t getBlock(int32_t x, int32_t y, int32_t z);

    BlockState getBlockState(int32_t x, int32_t y, int32_t z);

    bool peekBlockState(int32_t x, int32_t y, int32_t z, BlockState &out);

    const BlockState *peekBlockPtr(int32_t x, int32_t y, int32_t z, int layer = 0);

    bool isSolidAt(int32_t x, int32_t y, int32_t z);

    static bool isSolid(const BlockState &state);

    // shown: the blocks a player's client shows in place of these
    std::vector<AxisAlignedBB> getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor = nullptr,
                                                 const ShownBlocks *shown = nullptr);

    void getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor, std::vector<AxisAlignedBB> &out,
                           const ShownBlocks *shown = nullptr);

    // told of every block set through the level, either layer, once it is in place; one watcher at a time,
    // an empty one to stop
    void setBlockWatcher(std::function<void(int32_t, int32_t, int32_t)> watcher) {
        mBlockWatcher = std::move(watcher);
    }

    // between the two, a block change only notes its column, as the liquids of a tick do: the sky light of
    // each is worked out once at the end, however many of its blocks changed. For a burst of changes nobody
    // reads the light during
    void beginSkyLightBatch();

    void endSkyLightBatch();

    // true when getCollisionBoxes would surely come back empty, asked of whole chunk sections: a long move
    // through open sky or water is known free without walking its blocks. false tells nothing
    bool isFreeOfColliders(const AxisAlignedBB &area, const Actor *actor = nullptr);

    // actors others stand on like a block, the mover and its vehicle left out
    void appendCollidableActorBoxes(const AxisAlignedBB &area, const Actor *actor, std::vector<AxisAlignedBB> &out);

    void setBlockState(int32_t x, int32_t y, int32_t z, const BlockState &state);

    // an actor stays only under a block carrying its type
    void removeForeignBlockActor(const Vector3i &position, const BlockState &state, bool identifierChanged = false);

    BlockState getBlockStateAtLayer(int32_t x, int32_t y, int32_t z, int layer);

    void setBlockStateAtLayer(int32_t x, int32_t y, int32_t z, int layer, const BlockState &state);

    LiquidInfo getLiquidInfo(int32_t x, int32_t y, int32_t z, const ShownBlocks *shown = nullptr);

    Vector3f getLiquidFlowVector(const Vector3i &position, const ShownBlocks *shown = nullptr);

    void scheduleFluidTick(const Vector3i &position, int64_t delay = 1);

    void tick();

    VillageManager &getVillageManager() {
        return mVillageManager;
    }

    PoiManager &getPoiManager() {
        return mPoiManager;
    }

    void scheduleBlockUpdate(const Vector3i &position, int64_t delay = 1);

    void setOwner(ServerNetworkHandler *owner);

    ServerNetworkHandler *getOwner() const {
        return mOwner;
    }

    void setBlock(const Vector3i &position, const BlockState &state, bool update);

    void updateAround(const Vector3i &position);

    // `changed`: the neighbour whose change caused a normal update, null for the block itself
    void updateAt(const Vector3i &position, BlockUpdateType type, const Vector3i *changed = nullptr);

    void scheduleUpdate(const Vector3i &position, int64_t delay);

    bool isUpdateScheduled(const Vector3i &position) const;

    int64_t getScheduledUpdateDelay(const Vector3i &position) const {
        return mBlockUpdates.getRemainingDelay(position);
    }

    void cancelUpdate(const Vector3i &position);

    void tickBlockUpdates();

    size_t getScheduledUpdateCount() const {
        return mBlockUpdates.getScheduledCount();
    }

    void onBlockPlaced(const Vector3i &position, const BlockState &state, bool deferNeighbours = false);

    void onBlockBroken(const Vector3i &position, const BlockState &previous);

    void setActiveColumns(std::vector<int64_t> columns);

    std::vector<int64_t> takeNewlyResidentActiveColumns();

    bool isColumnActive(int32_t chunkX, int32_t chunkZ) const;

    // the same columns in rows of x, as a view source walks them
    const std::vector<int64_t> &getActiveColumnOrder() const {
        return mActiveColumnOrder;
    }

    // missing chunks keep their slot in the column order
    const std::vector<const LevelChunk *> &getActiveChunkOrder() const {
        return mActiveChunkOrder;
    }

    const std::unordered_set<int64_t> &getActiveColumns() const {
        return mActiveColumns;
    }

    size_t getScheduledFluidCount() const {
        return mLiquidPhysics.getScheduledCount();
    }

    size_t getLastFluidProcessedCount() const {
        return mLiquidPhysics.getLastProcessedCount();
    }

    NamedTickQueue &getNamedTicks() {
        return mNamedTicks;
    }

    // the experiments level.dat turns on, by toggle name
    const std::vector<std::string> &getExperiments() const {
        return mExperiments;
    }

    bool hasExperiment(const std::string &name) const;

    void setExperiments(std::vector<std::string> experiments) {
        mExperiments = std::move(experiments);
    }

    LiquidPhysicsSystem &getLiquidPhysics() {
        return mLiquidPhysics;
    }

    using FluidChange = LiquidChange;

    std::vector<FluidChange> consumeFluidChanges();

    int32_t getAirHash() const {
        return mGenerator->getAirHash();
    }

    int64_t getSeed() const {
        return mSeed;
    }

    int32_t pickBiome(int32_t x, int32_t y, int32_t z) const {
        return mGenerator->pickBiome(x, y, z);
    }

    const ChunkGenerator &getGenerator() const {
        return *mGenerator;
    }

    // before openStorage: the terrain of a registered generator, whose name level.dat keeps; false when there is none
    bool useGenerator(const std::string &name);

    // empty for the generators the game knows
    const std::string &getGeneratorName() const {
        return mGeneratorName;
    }

    // for work outliving the level (biome search on its own thread)
    std::shared_ptr<const ChunkGenerator> shareGenerator() const {
        return mGenerator;
    }

    // the raw terrain shared by the generation workers, null outside a worker's scratch level
    TerrainCache *getTerrainCache() const {
        return mTerrainCache;
    }

    void setTerrainCache(TerrainCache *cache) {
        mTerrainCache = cache;
    }

    // only while placing structures on a worker's scratch level
    void setStructureCentre(const LevelChunk *centre) {
        mStructureCentre = centre;
    }

    size_t processGeneratedChanges();

    std::vector<int64_t> consumeRepopulatedChunks();

    size_t getPendingChangeChunkCount() const {
        return mPendingBlockChanges.size();
    }

private:
    void _refreshChunkShapes(int32_t chunkX, int32_t chunkZ);

    void _syncPendingTicks(LevelChunk &chunk);

    // the chunk's PendingTicks, RandomTicks and named tick records into the queues
    void _loadPendingTicks(LevelChunk &chunk);

    void _dropPendingTicks(int32_t chunkX, int32_t chunkZ);

    void _tickNamedTicks();

    void _recordNeighborChange(int32_t x, int32_t y, int32_t z, const BlockState &previous, const BlockState &current);

    void _tickNeighborChanges();

    void _tickPregen();

    void _measurePregen();

    void _savePregen();

    void _forgetPregen();

    void _resumePregen();

    // sky columns relit once at the end of a liquid tick instead of once a write
    void _flushLightBatch();

    static constexpr int MAX_UPDATE_DEPTH = 512;

    static int64_t _packChunk(int32_t x, int32_t z);

    void _trackActiveChunk(int64_t column, const LevelChunk *chunk);

    enum class ChunkLoadPath { Synchronous, Asynchronous };

    void _notifyChunkLoad(int32_t x, int32_t z, bool generated, bool populated, ChunkLoadPath path);

    bool _isNotifyingSynchronousChunk(int64_t key) const;

    void _generate(LevelChunk &chunk);

    Vector3i _findWorldSpawn();

    int32_t _topSolidOrLiquidY(int32_t x, int32_t z);

    void _applyGeneratedChanges(const std::vector<GeneratedBlockChange> &changes);

    void _queueGeneratedChanges(std::vector<GeneratedBlockChange> changes);

    void _replayPendingChanges(int64_t key);

    void _keepWhilePopulating(const LevelChunk &chunk, int32_t x, int32_t y, int32_t z, int layer);

    void _restoreSpilledChanges(int64_t key, std::vector<GeneratedBlockChange> changes);

    void _flushPendingBlockChanges(bool includeInFlight);

    void _flushParkedChanges();

    bool _persistSpillAround(int32_t chunkX, int32_t chunkZ);

    void _queueCompletedSaves(int32_t chunkX, int32_t chunkZ);

    // a chunk loaded for its block actors or actors before its decoration came back gets that decoration's
    void _storeGeneratedContent(ChunkLoadResult &result);

    // the ones that came during a save: without wait, once its worlds are written
    void _storeWaitingEntities(bool wait);

    void _finishPendingChangeWrite(bool wait);

    size_t _generationBacklog() const {
        // parked changes only hold generation back once far beyond what storage is asked to take
        const size_t parkedOverflow = mPendingBlockChangeCount > MAX_PARKED_CHANGES
                                              ? mPendingBlockChangeCount - MAX_PARKED_CHANGES
                                              : 0;
        return mIncomingChanges.size() + parkedOverflow;
    }

    ServerNetworkHandler *mOwner = nullptr;
    int mSpawnProtectionRadius = -1;
    bool mSpawnProtectionOnCorner = false;
    Vector3i mSpawnPosition;
    Vector3i mDefaultSpawnPosition;
    bool mHasDefaultSpawnPosition = false;
    DrySpawn mDrySpawn;
    bool mBonusChestEnabled = false;
    bool mBonusChestSpawned = false;
    // stays set once the world ran in creative; the client then hides its achievements
    bool mLoadedInCreative = false;
    bool mEducationFeaturesEnabled = false;
    int32_t mEducationOffer = 0;
    uint32_t mWorldStartCount = DEFAULT_WORLD_START_COUNT;
    bool mHasSpawnPosition = false;
    BlockUpdateScheduler mBlockUpdates;
    int mUpdateDepth = 0;
    std::string mName;
    int mViewDistance;
    int64_t mSeed;
    DimensionType mDimension;
    uint32_t mWorldId = 0;
    std::shared_ptr<ChunkGenerator> mGenerator;
    std::string mGeneratorName;
    TerrainCache *mTerrainCache = nullptr;
    const LevelChunk *mStructureCentre = nullptr;
    LevelStorage mStorage;
    LiquidPhysicsSystem mLiquidPhysics;
    NamedTickQueue mNamedTicks;
    NeighborChangeQueue mNeighborChanges;
    void _joinAround(const Vector3i &position);

    // a change a script made, and which of its neighbours were air then: a block put there since does not hear of it
    struct DeferredNeighbourUpdate {
        Vector3i mChanged;
        uint8_t mAirFaces = 0;
    };

    std::vector<DeferredNeighbourUpdate> mDeferredNeighbourUpdates;
    std::vector<std::string> mExperiments;
    BaseGameVersion mBaseGameVersion;
    int64_t mLiquidTick = 0;
    bool mBatchLight = false;
    std::unordered_set<int64_t> mBatchedLightColumns;
    VillageManager mVillageManager;
    PoiManager mPoiManager;
    int32_t mSkyLightBatches = 0;
    std::function<void(int32_t, int32_t, int32_t)> mBlockWatcher;
    std::unordered_map<int64_t, LevelChunk> mChunks;
    // a level going away takes its chunks with it: whoever remembers one has to forget it
    struct ChunkMemoGuard {
        ~ChunkMemoGuard();
    } mChunkMemoGuard;
    static const size_t MAX_CHUNK_INSERTS_PER_TICK = 32;
    // drained results awaiting insertion; new requests wait at this many
    static const size_t MAX_COMPLETED_BACKLOG = 64;
    static const size_t GENERATED_CHANGES_BATCH = 1024;
    // generation admission waits on this queue: drained for the whole budget
    static constexpr std::chrono::milliseconds GENERATED_CHANGES_BUDGET{8};
    // high-water mark; results already accepted may overshoot it
    static constexpr size_t MAX_GENERATION_BACKLOG = 65536;
    // parked changes stay in memory for a load to pick up; merging rewrites each chunk's whole list: done as
    // they arrive it keeps the database compacting; a level save writes them instead
    static constexpr size_t PARKED_CHANGES_IN_MEMORY = 1 << 21;
    static constexpr size_t MAX_PARKED_CHANGES = PARKED_CHANGES_IN_MEMORY * 2;

    void _sweepOrphanChunks();

    void _markChunkSaved(int64_t key);

    void _saveLoadedMaps();

    std::unordered_map<int64_t, bool> mSavedChunkCache;
    MapDataManager mMaps;
    ClientSideGeneration::StructureGuard mStructureGuard;

    std::unordered_set<int64_t> mPendingChunks;
    // blocks set in a resident chunk while a worker populates its copy, in order
    std::unordered_map<int64_t, std::vector<GeneratedBlockChange>> mPopulatingEdits;
    // pregen requests in flight; kept so cancelChunkRequest never drops them: they are outside every
    // player's radius by definition
    // with their place in the spiral
    std::unordered_map<int64_t, uint32_t> mPregenKeys;
    // spiral cursor of the running pregen; main thread only
    int32_t mPregenCenterX = 0;
    int32_t mPregenCenterZ = 0;
    int32_t mPregenRadius = 0;
    int32_t mPregenRing = 0;
    int32_t mPregenIndex = 0;
    bool mPregenActive = false;
    uint32_t mPregenRequested = 0;
    uint32_t mPregenTotal = 0;
    int32_t mPregenLimit = 0;
    // what the limit allows now, in chunks
    double mPregenCredit = 0.0;
    std::chrono::steady_clock::time_point mPregenCreditTime;
    struct PregenSample {
        std::chrono::steady_clock::time_point mTime;
        uint32_t mDone;
    };
    // one a second
    std::deque<PregenSample> mPregenSamples;
    std::unordered_set<int64_t> mActiveColumns;
    // sorted by z, then x: block ticks run chunk by chunk in this order
    std::vector<int64_t> mActiveColumnOrder;
    std::vector<const LevelChunk *> mActiveChunkOrder;
    std::vector<int64_t> mNewlyResidentActiveColumns;
    std::deque<ChunkLoadResult> mCompletedChunks;
    struct ChunkLoadNotification {
        ChunkLoadNotification *mPrevious;
        int64_t mKey;
        ChunkLoadPath mPath;
        bool mRemoved = false;
    };
    ChunkLoadNotification *mChunkLoadNotification = nullptr;
    // Copying a chunk duplicates its whole palette, so queued saves are copied within a small time budget.
    static constexpr std::chrono::milliseconds DEFERRED_SAVE_BUDGET{3};
    // Copies wait in the worker queue until LevelDB writes them, so they are only made while few are queued.
    static constexpr size_t MAX_QUEUED_BACKGROUND_SAVES = 64;
    std::deque<int64_t> mDeferredSaves;
    // generated content final; saved while no generation runs
    std::deque<int64_t> mIdleSaves;
    // on a worker: a LevelDB write can block for seconds while compacting; actors being deleted are hidden
    // from loads, they cannot come back
    // generated entities not stored yet, by column
    std::unordered_map<int64_t, std::vector<Tag>> mWaitingEntities;
    std::vector<int64_t> mQueuedEntityErasures;
    std::vector<int64_t> mErasingEntityBatch;
    std::unordered_set<int64_t> mErasingEntities;
    std::future<bool> mEntityEraseWrite;

    void _flushEntityErasures(bool wait);
    std::unordered_set<int64_t> mRepopulatedChunks;
    std::unordered_map<int64_t, std::unordered_set<uint64_t>> mChunkLoaders;
    std::unordered_set<int64_t> mUnloadQueue;
    static constexpr size_t MAX_CHUNK_UNLOADS_PER_TICK = 8;
    static constexpr int32_t UNLOAD_SWEEP_INTERVAL_TICKS = 200;
    static constexpr size_t MAX_PREGEN_RESIDENT = 4096;
    static constexpr size_t MAX_PREGEN_UNLOADS_PER_TICK = 64;
    static constexpr int32_t PREGEN_SWEEP_INTERVAL_TICKS = 40;
    static constexpr size_t HEAP_TRIM_UNLOAD_THRESHOLD = 256;
    static constexpr size_t MAX_PACK_VISITS_PER_TICK = 4096;
    static constexpr std::chrono::microseconds PACK_BUDGET{2000};
    // snapshot of the loaded chunks for the pass in progress
    std::vector<int64_t> mPackKeys;
    size_t mPackCursor = 0;
    std::unordered_set<int64_t> mOrphanCandidates;
    std::unordered_set<int64_t> mOccupiedColumns;
    int32_t mUnloadSweepTicks = 0;
    size_t mUnloadedSinceTrim = 0;
    std::deque<GeneratedBlockChange> mIncomingChanges;
    std::unordered_map<int64_t, std::vector<GeneratedBlockChange>> mPendingBlockChanges;
    size_t mPendingBlockChangeCount = 0;
    size_t mPersistingChangeCount = 0;
    // how many parked changes a background save still has to hand to storage
    size_t mParkedChangesToFlush = 0;
    // in the write in flight; a batch of chunks per write: persisting keeps up with generation
    std::unordered_set<int64_t> mPersistingChangeKeys;
    static constexpr size_t MAX_PERSIST_BATCH_CHUNKS = 64;
    std::future<std::vector<GeneratedBlockChange>> mPendingChangeWrite;
    std::unique_ptr<ChunkWorker> mChunkWorker;
    int64_t mTime = 0;
    int64_t mWorldTick = 0;
    uint64_t mBlockRevision = 0;
    bool mTimePaused = false;
    bool mRaining = false;
    int32_t mRainTime = 0;
    bool mThundering = false;
    float mRainLevel = 0.0f;
    float mLightningLevel = 0.0f;
    int32_t mThunderTime = 0;
    int32_t mSkyLightSubtracted = 0;
    GameRules mGameRules;
    Level *mRulesOwner = nullptr;
    BlockActorStore mBlockActors{*this};
    std::vector<Tag> mGeneratedEntities;
    PacketBroadcaster mPacketBroadcaster;
    std::unordered_set<int64_t> mBlockLightQueue;
    SkyLightQueue mSkyLightQueue;

    Level(const std::string &name, int viewDistance, int64_t seed, DimensionType dimension,
          std::unique_ptr<entt::registry> ownedActorRegistry, entt::registry *actorRegistry);

    static void _detachActors(entt::registry &registry, const DimensionType *dimension);
    void _detachActors();
    std::unique_ptr<entt::registry> mOwnedActorRegistry;
    entt::registry *mActorRegistry;
};

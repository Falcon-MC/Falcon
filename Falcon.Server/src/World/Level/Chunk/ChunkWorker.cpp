#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/Chunk/ChunkWorkerLimits.h"

#include "Server/WorldGenMetrics.h"
#include "Core/Threading/ThreadName.h"
#include "World/Level/Block/PortalBlock.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Level/LightSystem.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include <pthread.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif
#include <sched.h>
#ifdef __linux__
#include <cerrno>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

struct SavedPortalSearch {
    Vector3i mOrigin;
    int32_t mMinY;
    int32_t mMaxY;
    std::vector<std::pair<int32_t, int32_t>> mColumns;
    std::promise<std::vector<Vector3i>> mResult;
};

namespace {
#ifdef __linux__
    const int WORKER_NICE_OFFSET = 10;
    const int LOWEST_NICE = 19;
#endif

    // lower quarter of the scheduling range: generation and storage never starve the tick thread
    void lowerCurrentThreadPriority() {
#ifdef __APPLE__
        // the scheduler picks cores by class there: below the tick, still on the fast cores; utility kept the
        // workers on the efficiency cores and halved generation
        if (pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0) == 0)
            return;
#endif
#ifdef __linux__
        // normal threads have a 0..0 priority range there: the code below changes nothing; nice is per thread
        // added to the inherited nice: an absolute value does nothing at that value and raises a server above it
        const id_t thread = (id_t) syscall(SYS_gettid);
        errno = 0;
        const int inherited = getpriority(PRIO_PROCESS, thread);
        if (errno == 0) {
            if (inherited >= LOWEST_NICE)
                return;
            if (setpriority(PRIO_PROCESS, thread, std::min(inherited + WORKER_NICE_OFFSET, LOWEST_NICE)) == 0)
                return;
        }
#endif
        sched_param parameters;
        int policy = 0;

        if (pthread_getschedparam(pthread_self(), &policy, &parameters) != 0)
            return;

        const int minimum = sched_get_priority_min(policy);
        const int maximum = sched_get_priority_max(policy);
        if (minimum < 0 || maximum < 0 || minimum >= maximum)
            return;

        parameters.sched_priority = minimum + (maximum - minimum) / 4;
        pthread_setschedparam(pthread_self(), policy, &parameters);
    }
}

ChunkWorker::ChunkWorker(const ChunkGenerator &generator, LevelStorage &storage)
        : mGenerator(generator), mStorage(storage), mRunning(false), mDiscardGeneration(false), mGeneratedCount(0),
          mLoadedCount(0), mSavedCount(0), mPopulatedCount(0), mLastGeneration(std::chrono::steady_clock::now()) {}

ChunkWorker::~ChunkWorker() {
    stop();
}

void ChunkWorker::start(size_t threadCount) {
    if (mRunning.load())
        return;

    const size_t count = std::max<size_t>(1, std::min(threadCount, MAX_THREADS));

    mQueues.clear();
    mQueues.reserve(count);
    for (size_t i = 0; i < count; ++i)
        mQueues.push_back(std::unique_ptr<TaskQueue<ChunkTask>>(new TaskQueue<ChunkTask>()));

    mSources.clear();
    mTerrainCache.reset(new TerrainCache(mGenerator));
    if (mGenerator.hasDecoration()) {
        mSources.reserve(count);
        for (size_t i = 0; i < count; ++i)
            mSources.push_back(std::unique_ptr<GeneratorChunkSource>(
                    new GeneratorChunkSource(mGenerator.getSeed(), mGenerator.getDimensionType(), *mTerrainCache)));
    }

    mRunning.store(true);
    mDiscardGeneration.store(false);

    mThreads.reserve(count);
    for (size_t i = 0; i < count; ++i)
        mThreads.push_back(std::thread(&ChunkWorker::_run, this, i));
}

void ChunkWorker::discardPendingGeneration() {
    mDiscardGeneration.store(true);
}

void ChunkWorker::cancelPending(int32_t chunkX, int32_t chunkZ) {
    if (mQueues.empty())
        return;

    const int64_t key = _packChunk(chunkX, chunkZ);
    for (std::unique_ptr<TaskQueue<ChunkTask>> &queue: mQueues) {
        // promises must keep their futures: saves, barriers, persist changes and entity erases stay
        std::vector<ChunkTask> dropped = queue->removeIf([key](const ChunkTask &task) {
            return (task.mKind == ChunkTask::Kind::Load || task.mKind == ChunkTask::Kind::Populate
                    || task.mKind == ChunkTask::Kind::Prepare)
                   && _packChunk(task.mX, task.mZ) == key;
        });

        for (ChunkTask &task: dropped) {
            // parked blocks of a dropped load exist nowhere else: back to the main thread for the final
            // save; the result returns the generation credit like any drained one
            if (task.mKind == ChunkTask::Kind::Load && !task.mChanges.empty()) {
                ChunkLoadResult result;
                result.mX = task.mX;
                result.mZ = task.mZ;
                result.mSpilledChanges = std::move(task.mChanges);
                mCompleted.push(std::move(result));
            } else if (task.mKind != ChunkTask::Kind::Prepare) {
                mOutstandingGeneration.fetch_sub(1);
            }
        }
    }
}

void ChunkWorker::stop() {
    if (!mRunning.load())
        return;

    mRunning.store(false);

    for (std::unique_ptr<TaskQueue<ChunkTask>> &queue: mQueues)
        queue->close();

    for (std::thread &thread: mThreads) {
        if (thread.joinable())
            thread.join();
    }

    mThreads.clear();
    mQueues.clear();
    mSources.clear();
    mTerrainCache.reset();
    mCompleted.close();
}

// one queue per chunk: a save and a later load run in order on one thread, no storage race; fully
// mixed: a player's streamed chunks spread over the workers
size_t ChunkWorker::_queueIndexFor(int32_t chunkX, int32_t chunkZ) const {
    uint64_t key = ((uint64_t) (uint32_t) chunkX << 32) | (uint32_t) chunkZ;
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdull;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ull;
    key ^= key >> 33;
    return (size_t) (key % mQueues.size());
}

// pop order within a queue: quick storage ops so a load or a waiting future never sits behind a heavy
// decoration, then dependency prep, streaming loads, decoration; retries and barriers keep their place,
// a barrier only means everything queued before it ran; equal ranks load nearest a player first
static int rankFor(const ChunkTask &task) {
    switch (task.mKind) {
        case ChunkTask::Kind::Save:
        case ChunkTask::Kind::PersistChanges:
        case ChunkTask::Kind::EraseEntities:
            return 0;
        case ChunkTask::Kind::Prepare:
            return task.mRetry ? 4 : 1;
        case ChunkTask::Kind::Load:
            return 2;
        case ChunkTask::Kind::Populate:
            return 3;
        case ChunkTask::Kind::Barrier:
            return 5;
        case ChunkTask::Kind::SearchSavedPortals:
            return 3;
    }
    return 3;
}

bool ChunkWorker::_reserveGeneration() {
    if (!mRunning.load() || mDiscardGeneration.load())
        return false;

    const size_t limit = ChunkWorkerLimits::outstandingGeneration(mGenerator);
    size_t count = mOutstandingGeneration.load();
    while (count < limit) {
        if (mOutstandingGeneration.compare_exchange_weak(count, count + 1))
            return true;
    }
    return false;
}

bool ChunkWorker::requestLoad(int32_t chunkX, int32_t chunkZ, std::vector<GeneratedBlockChange> &parked,
                              int32_t priority) {
    if (mQueues.empty() || !_reserveGeneration())
        return false;

    ChunkTask task;
    task.mKind = ChunkTask::Kind::Load;
    task.mX = chunkX;
    task.mZ = chunkZ;
    task.mChanges = std::move(parked);
    task.mPriority = priority;
    parked.clear();
    mQueues[_queueIndexFor(chunkX, chunkZ)]->push(std::move(task));
    return true;
}

int64_t ChunkWorker::_packChunk(int32_t chunkX, int32_t chunkZ) {
    return ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
}

void ChunkWorker::requestSave(std::unique_ptr<LevelChunk> chunk) {
    if (chunk == nullptr || mQueues.empty())
        return;

    ChunkTask task;
    task.mKind = ChunkTask::Kind::Save;
    task.mX = chunk->getX();
    task.mZ = chunk->getZ();
    task.mChunk = std::move(chunk);

    {
        std::lock_guard<std::mutex> lock(mPendingSavesMutex);
        mPendingSaves[_packChunk(task.mX, task.mZ)]++;
    }

    mQueues[_queueIndexFor(task.mX, task.mZ)]->push(std::move(task));
}

size_t ChunkWorker::getPendingSaveCount() const {
    std::lock_guard<std::mutex> lock(mPendingSavesMutex);
    return mPendingSaves.size();
}

bool ChunkWorker::hasPendingSave(int32_t chunkX, int32_t chunkZ) const {
    std::lock_guard<std::mutex> lock(mPendingSavesMutex);
    const int64_t key = _packChunk(chunkX, chunkZ);
    return mPendingSaves.count(key) != 0 || mFailedSaves.count(key) != 0;
}

bool ChunkWorker::hasFailedSave(int32_t chunkX, int32_t chunkZ) const {
    std::lock_guard<std::mutex> lock(mPendingSavesMutex);
    return mFailedSaves.count(_packChunk(chunkX, chunkZ)) != 0;
}

bool ChunkWorker::waitForSaves() {
    std::vector<std::future<void>> barriers;
    for (auto &queue: mQueues) {
        ChunkTask task;
        task.mKind = ChunkTask::Kind::Barrier;
        task.mBarrier = std::make_shared<std::promise<void>>();
        barriers.push_back(task.mBarrier->get_future());
        queue->push(std::move(task));
    }
    for (auto &barrier: barriers)
        barrier.get();
    std::lock_guard<std::mutex> lock(mPendingSavesMutex);
    return mFailedSaves.empty();
}

bool ChunkWorker::requestPopulate(std::unique_ptr<LevelChunk> chunk) {
    if (chunk == nullptr || mQueues.empty() || !_reserveGeneration())
        return false;

    ChunkTask task;
    task.mKind = ChunkTask::Kind::Populate;
    task.mX = chunk->getX();
    task.mZ = chunk->getZ();
    task.mChunk = std::move(chunk);
    mQueues[_queueIndexFor(task.mX, task.mZ)]->push(std::move(task));
    return true;
}

std::future<std::vector<GeneratedBlockChange>>
ChunkWorker::requestPersistChanges(int32_t chunkX, int32_t chunkZ, std::vector<GeneratedBlockChange> changes) {
    ChunkTask task;
    task.mKind = ChunkTask::Kind::PersistChanges;
    task.mX = chunkX;
    task.mZ = chunkZ;
    task.mChanges = std::move(changes);
    task.mChangesResult = std::make_shared<std::promise<std::vector<GeneratedBlockChange>>>();
    auto result = task.mChangesResult->get_future();
    if (mQueues.empty() || !mRunning.load()) {
        task.mChangesResult->set_value(std::move(task.mChanges));
        return result;
    }
    mQueues[_queueIndexFor(chunkX, chunkZ)]->push(std::move(task));
    return result;
}

std::future<bool> ChunkWorker::requestEraseEntities(std::vector<int64_t> uniqueIds) {
    ChunkTask task;
    task.mKind = ChunkTask::Kind::EraseEntities;
    task.mEntityIds = std::move(uniqueIds);
    task.mEntityEraseResult = std::make_shared<std::promise<bool>>();
    std::future<bool> done = task.mEntityEraseResult->get_future();
    if (mQueues.empty() || !mRunning.load()) {
        task.mEntityEraseResult->set_value(mStorage.eraseEntities(task.mEntityIds));
        return done;
    }
    mQueues[0]->push(std::move(task));
    return done;
}

std::future<std::vector<Vector3i>> ChunkWorker::requestSavedPortals(
        const Vector3i &origin, int32_t minY, int32_t maxY, std::vector<std::pair<int32_t, int32_t>> columns) {
    static constexpr size_t MAX_SEARCHES = 2;
    if (!mRunning.load() || mDiscardGeneration.load() || mOutstandingPortalSearches.load() >= MAX_SEARCHES)
        return {};

    ChunkTask task;
    task.mKind = ChunkTask::Kind::SearchSavedPortals;
    task.mPortalSearch = std::make_shared<SavedPortalSearch>(origin, minY, maxY, std::move(columns));
    auto result = task.mPortalSearch->mResult.get_future();
    mOutstandingPortalSearches.fetch_add(1);
    mQueues[_queueIndexFor(origin.x >> 4, origin.z >> 4)]->push(std::move(task));
    return result;
}

std::vector<ChunkLoadResult> ChunkWorker::drainCompleted() {
    auto results = mCompleted.drain();
    mOutstandingGeneration.fetch_sub(results.size());

    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (mOutstandingGeneration.load() != 0 || !results.empty()) {
        mLastGeneration = now;
        mCachesReleased = false;
    } else if (!mCachesReleased && mTerrainCache != nullptr && now - mLastGeneration >= CACHE_IDLE_RELEASE) {
        mTerrainCache->clear();
        mCachesReleased = true;
    }
    return results;
}

uint64_t ChunkWorker::getTerrainGenerations() const {
    return mTerrainCache == nullptr ? 0 : mTerrainCache->getTerrainGenerations();
}

uint64_t ChunkWorker::getDecorationCount() const {
    return mTerrainCache == nullptr ? 0 : mTerrainCache->getDecorationCount();
}

void ChunkWorker::_shareNeeds(int32_t chunkX, int32_t chunkZ, size_t sourceIndex) {
    if (mQueues.size() < 2 || sourceIndex >= mSources.size())
        return;

    // only to idle workers: busy ones build what their own chunks need, mostly the same
    std::vector<size_t> idle;
    for (size_t queue = 0; queue < mQueues.size(); queue++) {
        if (queue != sourceIndex && mQueues[queue]->empty())
            idle.push_back(queue);
    }

    // even with every queue busy, workers can fill different holes before waiting on a shared decoration
    const std::vector<GeneratorChunkSource::Need> needs = mSources[sourceIndex]->missing(chunkX, chunkZ);
    // reversed onto the fronts: each queue takes its share in order, terrain first
    size_t next = 0;
    for (auto need = needs.rbegin(); !idle.empty() && need != needs.rend(); ++need) {
        ChunkTask task;
        task.mKind = ChunkTask::Kind::Prepare;
        task.mX = need->mX;
        task.mZ = need->mZ;
        task.mPrepareDecoration = need->mDecoration;
        mQueues[idle[next++ % idle.size()]]->pushFront(std::move(task));
    }
    // take ready decorations in dependency order before waiting on a busy neighbour
    for (const GeneratorChunkSource::Need &need: needs)
        mSources[sourceIndex]->prepare(need);
}

size_t ChunkWorker::getPendingTaskCount() const {
    size_t total = 0;
    for (const std::unique_ptr<TaskQueue<ChunkTask>> &queue: mQueues)
        total += queue->size();

    return total;
}

void ChunkWorker::_processLoad(ChunkTask &task, size_t sourceIndex) {
    std::unique_ptr<LevelChunk> chunk(new LevelChunk(task.mX, task.mZ));
    chunk->setDimension(mGenerator.getDimensionType());

    if (mStorage.isOpen()) {
        const auto start = std::chrono::steady_clock::now();
        const bool loaded = mStorage.loadChunk(*chunk);
        WorldGenMetrics::addDiskLoad(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        if (loaded) {
            mLoadedCount.fetch_add(1);
            _finishChunk(std::move(chunk), sourceIndex, false, false, std::move(task.mChanges));
            return;
        }
    }

    const auto start = std::chrono::steady_clock::now();
    mGeneratedCount.fetch_add(1);
    _finishChunk(std::move(chunk), sourceIndex, false, true, std::move(task.mChanges));
    WorldGenMetrics::addGeneration(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
}

void ChunkWorker::_finishChunk(std::unique_ptr<LevelChunk> chunk, size_t sourceIndex, bool replacesResident,
                               bool generated, std::vector<GeneratedBlockChange> parked) {
    ChunkLoadResult result;
    result.mX = chunk->getX();
    result.mZ = chunk->getZ();
    result.mReplacesResident = replacesResident;
    result.mGenerated = generated;

    if (!mGenerator.hasDecoration() && (generated || (mGenerator.canFail() && !chunk->isPopulated()))
        && !mGenerator.tryGenerate(*chunk)) {
        result.mSpilledChanges = std::move(parked);
        mCompleted.push(std::move(result));
        return;
    }

    // blocks spilled by neighbour features while absent; in-memory ones are newer than the stored ones: last
    std::vector<GeneratedBlockChange> spilled;
    if (mStorage.isOpen())
        spilled = mStorage.loadPendingBlockChanges(result.mX, result.mZ);
    const bool stored = !spilled.empty();
    spilled.insert(spilled.end(), std::make_move_iterator(parked.begin()), std::make_move_iterator(parked.end()));

    const auto applySpilled = [&]() {
        for (const GeneratedBlockChange &change: spilled) {
            if (change.mY < LevelChunk::MIN_Y || change.mY > LevelChunk::MAX_Y)
                continue;

            chunk->setBlock(change.mX & 15, change.mY, change.mZ & 15, change.mLayer, *change.mState);
        }
    };

    if (!mGenerator.hasDecoration()) {
        const bool wasUnpopulated = !chunk->isPopulated();
        chunk->setPopulated(true);
        applySpilled();
        if (wasUnpopulated)
            chunk->markDirty();
    } else if (generated && sourceIndex >= mSources.size()) {
        *chunk = mTerrainCache->terrain(result.mX, result.mZ);
        applySpilled();
    } else if (!chunk->isPopulated() && sourceIndex < mSources.size()) {
        std::vector<Tag> blockActors;
        std::vector<Tag> entities;
        if (generated) {
            _shareNeeds(result.mX, result.mZ, sourceIndex);
            *chunk = mSources[sourceIndex]->generate(result.mX, result.mZ, blockActors, entities);
        } else {
            if (!chunk->hasHeightmap())
                LightSystem::computeHeightmap(*chunk);
            mSources[sourceIndex]->populate(*chunk, blockActors, entities);
        }
        // spills of an older world, whose neighbours' decorations wrote into absent chunks
        applySpilled();
        chunk->markDirty();
        mPopulatedCount.fetch_add(1);

        if (!blockActors.empty() && mStorage.isOpen()) {
            std::vector<Tag> saved = mStorage.loadBlockEntities(result.mX, result.mZ);
            saved.insert(saved.end(), blockActors.begin(), blockActors.end());
            mStorage.saveBlockEntities(result.mX, result.mZ, saved);
        }
        result.mBlockActors = std::move(blockActors);
        result.mEntities = std::move(entities);
    } else {
        applySpilled();
    }

    if (stored)
        mStorage.erasePendingBlockChanges(result.mX, result.mZ);
    // applied by the worker; exist nowhere else: restored if the result is dropped
    result.mSpilledChanges = std::move(spilled);

    chunk->compactBiomes();
    // no sky light: only read around players, computed by Level on first use; most streamed chunks never
    // need its arrays
    if (Dimension::hasSkyLight(chunk->getDimension()))
        LightSystem::computeHeightmap(*chunk);
    LightSystem::computeBlockLight(*chunk);

    result.mChunk = std::move(chunk);

    mCompleted.push(std::move(result));
}

void ChunkWorker::_processSave(ChunkTask &task) {
    bool saved = false;
    try {
        saved = task.mChunk != nullptr && mStorage.isOpen() && mStorage.saveChunk(*task.mChunk);
    } catch (...) {
        saved = false;
    }
    if (saved)
        mSavedCount.fetch_add(1);

    std::lock_guard<std::mutex> lock(mPendingSavesMutex);
    const int64_t key = _packChunk(task.mX, task.mZ);
    if (saved)
        mFailedSaves.erase(key);
    else
        mFailedSaves.insert(key);
    const auto pending = mPendingSaves.find(key);
    if (pending != mPendingSaves.end() && --pending->second == 0)
        mPendingSaves.erase(pending);
}

void ChunkWorker::_processPersistChanges(ChunkTask &task) {
    // several chunks per task, merged one by one; only the failed ones are handed back
    std::unordered_map<int64_t, std::vector<GeneratedBlockChange>> byChunk;
    for (GeneratedBlockChange &change: task.mChanges) {
        const int64_t key = ((int64_t) (change.mX >> 4) << 32) | (uint32_t) (change.mZ >> 4);
        byChunk[key].push_back(std::move(change));
    }

    std::vector<GeneratedBlockChange> failed;
    for (auto &entry: byChunk) {
        bool saved = false;
        try {
            saved = mStorage.mergePendingBlockChanges((int32_t) (entry.first >> 32),
                                                      (int32_t) (entry.first & 0xffffffff), entry.second);
        } catch (...) {
            saved = false;
        }
        if (!saved)
            failed.insert(failed.end(), std::make_move_iterator(entry.second.begin()),
                          std::make_move_iterator(entry.second.end()));
    }

    task.mChangesResult->set_value(std::move(failed));
    task.mChangesResult.reset();
}

void ChunkWorker::_run(size_t queueIndex) {
    falcon::setCurrentThreadName(("Falcon-ChunkW-" + std::to_string(queueIndex)).c_str());
    lowerCurrentThreadPriority();

    TaskQueue<ChunkTask> &queue = *mQueues[queueIndex];
    ChunkTask task;

    while (queue.waitPopLowest(task, [](const ChunkTask &left, const ChunkTask &right) {
        const int leftRank = rankFor(left);
        const int rightRank = rankFor(right);
        return leftRank != rightRank ? leftRank < rightRank : left.mPriority < right.mPriority;
    })) {
        if (task.mKind == ChunkTask::Kind::Barrier) {
            task.mBarrier->set_value();
            task.mBarrier.reset();
            continue;
        }
        if (task.mKind == ChunkTask::Kind::PersistChanges) {
            _processPersistChanges(task);
            continue;
        }
        // no credit: dropped when generation is discarded
        if (task.mKind == ChunkTask::Kind::Prepare) {
            if (!mDiscardGeneration.load()
                && !mSources[queueIndex]->prepare({task.mX, task.mZ, task.mPrepareDecoration})) {
                // behind the rest of the queue; alone, after the next decoration ends instead of spinning
                if (queue.empty())
                    mTerrainCache->awaitDecoration(PREPARE_RETRY);
                task.mRetry = true;
                queue.push(std::move(task));
                task = ChunkTask();
            }
            continue;
        }
        if (task.mKind == ChunkTask::Kind::EraseEntities) {
            bool saved = false;
            try {
                saved = mStorage.eraseEntities(task.mEntityIds);
            } catch (...) {
                saved = false;
            }
            task.mEntityEraseResult->set_value(saved);
            continue;
        }
        if (task.mKind == ChunkTask::Kind::SearchSavedPortals) {
            std::shared_ptr<SavedPortalSearch> search = std::move(task.mPortalSearch);
            try {
                std::vector<Vector3i> portals;
                for (const auto &[x, z]: search->mColumns) {
                    if (mDiscardGeneration.load())
                        break;

                    LevelChunk chunk(x, z);
                    chunk.setDimension(mGenerator.getDimensionType());
                    if (!mStorage.loadChunk(chunk))
                        continue;

                    if (auto portal = PortalBlock::findPortalInChunk(chunk, search->mOrigin, search->mMinY, search->mMaxY))
                        portals.push_back(*portal);
                }
                search->mResult.set_value(std::move(portals));
            } catch (...) {
                search->mResult.set_exception(std::current_exception());
            }
            mOutstandingPortalSearches.fetch_sub(1);
            continue;
        }
        // saves never dropped: player changes would be lost
        if (task.mKind != ChunkTask::Kind::Save && mDiscardGeneration.load()) {
            // parked blocks of a dropped load exist nowhere else: back to the main thread for the final save;
            // the result returns the generation credit
            if (task.mKind == ChunkTask::Kind::Load && !task.mChanges.empty()) {
                ChunkLoadResult result;
                result.mX = task.mX;
                result.mZ = task.mZ;
                result.mSpilledChanges = std::move(task.mChanges);
                mCompleted.push(std::move(result));
            } else {
                mOutstandingGeneration.fetch_sub(1);
            }
            task.mChunk.reset();
            task.mChanges.clear();
            continue;
        }

        if (task.mKind == ChunkTask::Kind::Load)
            _processLoad(task, queueIndex);
        else if (task.mKind == ChunkTask::Kind::Populate)
            _finishChunk(std::move(task.mChunk), queueIndex, true, false, std::move(task.mChanges));
        else if (task.mKind == ChunkTask::Kind::Save)
            _processSave(task);

        task.mChunk.reset();
        task.mChanges.clear();
    }
}

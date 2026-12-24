#include "Falcon/Plugin/PluginScheduler.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/ThreadName.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace {
    // how long stopping a plugin or the server waits for its running async job
    constexpr std::chrono::seconds JOB_WAIT{10};

    // plugin code is foreign: a task exception is caught here, never unwinds through the tick loop
    void runGuarded(const std::string &pluginName, FalconTask task, void *userData, const char *what) {
        if (task == nullptr)
            return;

        try {
            task(userData);
        } catch (...) {
            LOG_ERROR(LogAreaID::Server, "[%s] %s threw an exception", pluginName.c_str(), what);
        }
    }

    bool accepts(const LoadedPlugin &plugin) {
        return !plugin.mStopping && !plugin.mStopped;
    }
}

PluginScheduler::PluginScheduler() : mState(std::make_shared<State>()) {
    mWorker = std::thread(&PluginScheduler::_workerLoop, mState);
}

PluginScheduler::~PluginScheduler() {
    shutdown();
}

uint64_t PluginScheduler::schedule(LoadedPlugin &plugin, FalconTask task, void *userData, uint64_t delayTicks,
                                   uint64_t periodTicks) {
    auto entry = std::make_shared<Task>();
    entry->mId = mNextId++;
    entry->mPlugin = &plugin;
    entry->mTask = task;
    entry->mUserData = userData;
    entry->mPeriod = periodTicks;
    std::lock_guard<std::mutex> lock(mTasksMutex);
    // under the lock: a stopPlugin on another thread must not slip in between the check and the push
    if (!accepts(plugin))
        return 0;
    entry->mNextTick = mCurrentTick + std::max<uint64_t>(delayTicks, 1);
    mTasks.push_back(entry);
    return entry->mId;
}

uint64_t PluginScheduler::runAsync(LoadedPlugin &plugin, FalconTask work, FalconTask done, void *userData) {
    const uint64_t id = mNextId++;
    AsyncJob job;
    job.mId = id;
    job.mPlugin = &plugin;
    job.mWork = work;
    job.mDone = done;
    job.mUserData = userData;
    job.mPluginName = plugin.mDescription.mName;
    {
        std::lock_guard<std::mutex> lock(mState->mMutex);
        if (mState->mStopping || !accepts(plugin))
            return 0;
        mState->mPending.push_back(std::move(job));
    }
    mState->mWorkReady.notify_one();
    return id;
}

bool PluginScheduler::cancel(uint64_t id, const LoadedPlugin *caller) {
    std::lock_guard<std::mutex> lock(mTasksMutex);
    for (const std::shared_ptr<Task> &task: mTasks) {
        if (task->mId != id)
            continue;
        if (caller != nullptr && task->mPlugin != caller)
            return false;
        task->mCancelled = true;
        return true;
    }
    return true;
}

bool PluginScheduler::stopPlugin(LoadedPlugin &plugin, bool runCompletions) {
    plugin.mStopping = true;
    {
        std::lock_guard<std::mutex> lock(mTasksMutex);
        for (const std::shared_ptr<Task> &task: mTasks) {
            if (task->mPlugin == &plugin)
                task->mCancelled = true;
        }
    }

    std::deque<AsyncJob> owed;
    bool finished = true;
    {
        std::unique_lock<std::mutex> lock(mState->mMutex);
        const auto take = [&plugin, &owed](std::deque<AsyncJob> &jobs) {
            for (auto it = jobs.begin(); it != jobs.end();) {
                if (it->mPlugin != &plugin) {
                    ++it;
                    continue;
                }
                owed.push_back(std::move(*it));
                it = jobs.erase(it);
            }
        };
        take(mState->mPending);
        if (!mState->mJobFinished.wait_for(lock, JOB_WAIT,
                                           [this, &plugin] { return mState->mRunningPlugin != &plugin; })) {
            // its completion is dropped when it ends: the plugin has torn down what it would use
            finished = false;
            mState->mStopped.insert(&plugin);
            LOG_ERROR(LogAreaID::Server, "[%s] An asynchronous task is still running after %lld seconds",
                      plugin.mDescription.mName.c_str(), (long long) JOB_WAIT.count());
        }
        take(mState->mCompleted);
    }

    if (runCompletions) {
        for (const AsyncJob &job: owed)
            _runCompletion(job);
    }
    return finished;
}

void PluginScheduler::tick() {
    std::vector<std::shared_ptr<Task>> due;
    uint64_t now;
    {
        std::lock_guard<std::mutex> lock(mTasksMutex);
        now = ++mCurrentTick;
        for (const std::shared_ptr<Task> &task: mTasks) {
            if (!task->mCancelled && task->mNextTick <= now && task->mPlugin->mEnabled)
                due.push_back(task);
        }
    }

    // a task scheduled while these run waits for the next tick; one cancelled by an earlier one is skipped
    for (const std::shared_ptr<Task> &task: due) {
        if (task->mCancelled)
            continue;
        {
            const PluginApiGuard::CallScope scope(task->mPlugin);
            runGuarded(task->mPlugin->mDescription.mName, task->mTask, task->mUserData, "A task");
        }
        if (task->mPeriod == 0)
            task->mCancelled = true;
        else
            task->mNextTick = now + task->mPeriod;
    }

    {
        std::lock_guard<std::mutex> lock(mTasksMutex);
        mTasks.erase(std::remove_if(mTasks.begin(), mTasks.end(),
                                    [](const std::shared_ptr<Task> &task) { return (bool) task->mCancelled; }),
                     mTasks.end());
    }

    // completion callbacks always run here on the main thread, where game state is safe to touch
    std::deque<AsyncJob> completed;
    {
        std::lock_guard<std::mutex> lock(mState->mMutex);
        completed.swap(mState->mCompleted);
    }

    for (const AsyncJob &job: completed) {
        if (accepts(*job.mPlugin))
            _runCompletion(job);
    }
}

void PluginScheduler::shutdown() {
    bool finished;
    {
        std::unique_lock<std::mutex> lock(mState->mMutex);
        if (mState->mStopping)
            return;
        mState->mStopping = true;
        mState->mWorkReady.notify_all();
        finished = mState->mJobFinished.wait_for(lock, JOB_WAIT, [this] { return mState->mRunningId == 0; });
    }

    if (mWorker.joinable()) {
        if (finished) {
            mWorker.join();
        } else {
            // safe to leave behind: any plugin it still runs inside was detained (kept alive) by
            // _disable/_release, and this State is shared with the worker
            LOG_ERROR(LogAreaID::Server, "An asynchronous plugin task is still running at shutdown: it is left behind");
            mWorker.detach();
        }
    }

    {
        std::lock_guard<std::mutex> lock(mTasksMutex);
        mTasks.clear();
    }

    // plugins still running here were never enabled, so never disabled either: they are owed their completions
    std::deque<AsyncJob> remaining;
    {
        std::lock_guard<std::mutex> lock(mState->mMutex);
        remaining.swap(mState->mCompleted);
        remaining.insert(remaining.end(), mState->mPending.begin(), mState->mPending.end());
        mState->mPending.clear();
    }

    for (const AsyncJob &job: remaining) {
        if (accepts(*job.mPlugin))
            _runCompletion(job);
    }
}

void PluginScheduler::_runCompletion(const AsyncJob &job) {
    const PluginApiGuard::CallScope scope(job.mPlugin);
    runGuarded(job.mPluginName, job.mDone, job.mUserData, "An asynchronous completion");
}

void PluginScheduler::_workerLoop(std::shared_ptr<State> state) {
    falcon::setCurrentThreadName("Falcon-Async");
    for (;;) {
        AsyncJob job;
        {
            std::unique_lock<std::mutex> lock(state->mMutex);
            state->mWorkReady.wait(lock, [&state] { return state->mStopping || !state->mPending.empty(); });

            if (state->mStopping)
                return;

            job = std::move(state->mPending.front());
            state->mPending.pop_front();
            state->mRunningId = job.mId;
            state->mRunningPlugin = job.mPlugin;
            job.mPlugin->mRunningJobs.fetch_add(1, std::memory_order_relaxed);
        }

        {
            const PluginApiGuard::CallScope scope(job.mPlugin);
            runGuarded(job.mPluginName, job.mWork, job.mUserData, "An asynchronous task");
        }

        {
            std::lock_guard<std::mutex> lock(state->mMutex);
            state->mRunningId = 0;
            state->mRunningPlugin = nullptr;
            // last touch of the plugin: a teardown waiting on the counter may free it after this
            job.mPlugin->mRunningJobs.fetch_sub(1, std::memory_order_release);
            if (state->mStopped.erase(job.mPlugin) == 0)
                state->mCompleted.push_back(std::move(job));
        }
        state->mJobFinished.notify_all();
    }
}

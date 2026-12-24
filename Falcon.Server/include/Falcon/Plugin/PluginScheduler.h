#pragma once

#include <falcon/falcon_api.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

struct LoadedPlugin;

// schedule, runAsync and cancel are safe from any thread; tick, stopPlugin and shutdown run on the main thread
class PluginScheduler {
public:
    PluginScheduler();

    ~PluginScheduler();

    // 0 once the plugin is stopping
    uint64_t schedule(LoadedPlugin &plugin, FalconTask task, void *userData, uint64_t delayTicks, uint64_t periodTicks);

    uint64_t runAsync(LoadedPlugin &plugin, FalconTask work, FalconTask done, void *userData);

    // false when the task belongs to another plugin than the caller; an unknown or finished id is a no-op
    bool cancel(uint64_t id, const LoadedPlugin *caller);

    // before the plugin's onDisable: its tasks stop, its unrun jobs are dropped and the running one is awaited;
    // the completions it is owed then run here when runCompletions is set, so none runs after onDisable
    // false when a job was still running after the wait: the caller must not tear the plugin down under it
    bool stopPlugin(LoadedPlugin &plugin, bool runCompletions);

    void tick();

    void shutdown();

private:
    struct Task {
        uint64_t mId;
        LoadedPlugin *mPlugin;
        FalconTask mTask;
        void *mUserData;
        uint64_t mNextTick;
        uint64_t mPeriod;
        std::atomic<bool> mCancelled{false};
    };

    struct AsyncJob {
        uint64_t mId = 0;
        LoadedPlugin *mPlugin = nullptr;
        FalconTask mWork = nullptr;
        FalconTask mDone = nullptr;
        void *mUserData = nullptr;
        // for the log once the plugin may be gone
        std::string mPluginName;
    };

    // shared with the worker: a worker stuck in a job at shutdown is left behind with it, not with freed memory
    struct State {
        std::mutex mMutex;
        std::condition_variable mWorkReady;
        std::condition_variable mJobFinished;
        std::deque<AsyncJob> mPending;
        std::deque<AsyncJob> mCompleted;
        // the job the worker is running, 0 for none
        uint64_t mRunningId = 0;
        const LoadedPlugin *mRunningPlugin = nullptr;
        // plugins whose late completions are dropped
        std::unordered_set<const LoadedPlugin *> mStopped;
        bool mStopping = false;
    };

    static void _workerLoop(std::shared_ptr<State> state);

    static void _runCompletion(const AsyncJob &job);

    std::mutex mTasksMutex;
    std::vector<std::shared_ptr<Task>> mTasks;
    uint64_t mCurrentTick = 0;
    std::atomic<uint64_t> mNextId{1};

    std::shared_ptr<State> mState;
    std::thread mWorker;
};

#pragma once

#include "Falcon/Plugin/NativeLibrary.h"
#include "Falcon/Plugin/PluginDescription.h"

#include <falcon/falcon_api.h>

#include <atomic>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

// registered while it exists, so a stale plugin handle is refused
struct LoadedPlugin {
    LoadedPlugin();

    ~LoadedPlugin();

    LoadedPlugin(const LoadedPlugin &) = delete;

    LoadedPlugin &operator=(const LoadedPlugin &) = delete;

    static bool exists(const LoadedPlugin *plugin);

    PluginDescription mDescription;
    std::string mDirectory;
    std::string mDataFolder;
    std::vector<std::string> mCommands;
    std::unordered_set<uint64_t> mWindowPlayers;
    std::unique_ptr<NativeLibrary> mLibrary;
    FalconPluginCallbacks mCallbacks{};
    // recipes it added, and vanilla recipes it turned off: both undone when it stops
    std::vector<std::string> mRecipes;
    std::vector<std::string> mDisabledRecipes;
    // its texts in Localization, 0 until it gives some
    uint32_t mTranslationSource = 0;
    std::unordered_set<uint64_t> mSimulatedPlayers;
    std::shared_ptr<void> mInstance;
    // read by the async worker
    std::atomic<bool> mEnabled = false;
    // being disabled: no new task or async job is taken
    std::atomic<bool> mStopping = false;
    // disabled, or its load failed: its handle is refused
    std::atomic<bool> mStopped = false;
    // async jobs currently inside the plugin's code, so a teardown never runs under a running job
    std::atomic<uint32_t> mRunningJobs = 0;
    // its teardown was abandoned with a job still running: kept alive, never destroyed
    std::atomic<bool> mDetained = false;
};

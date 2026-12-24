#include "Adapters.h"

#include <BuildInfo.h>
#include <Core/Debug/BedrockLog.h>
#include <Core/Threading/ThreadName.h>
#include <Falcon/Plugin/PluginManager.h>
#include <falcon/internal/InternalPlugin.hpp>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/syscall.h>
#endif

#include "Server/Commands/Command.h"
#include "Server/Commands/CommandOrigin.h"
#include "application/spark_application.h"
#include "core/command/arguments.h"
#include "core/config/spark_config.h"
#include "core/config/trusted_viewers.h"
#include "core/stats/executable_hash.h"
#include "net/profile_file.h"

namespace {

std::uint64_t currentThreadId() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(::GetCurrentThreadId());
#else
    return static_cast<std::uint64_t>(::syscall(SYS_gettid));
#endif
}

class SparkCommand : public Command {
public:
    SparkCommand(spark::SparkApplication &app, std::atomic<std::uint64_t> &mainTid)
            : Command("spark", "spark profiler and server diagnostics", "/spark <profiler|tps|health|...>"),
              mApp(app), mMainTid(mainTid) {}

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override {
        if (mMainTid.load() == 0)
            mMainTid.store(currentThreadId());

        std::vector<std::string> tokens;
        for (const std::string &argument: arguments) {
            std::vector<std::string> parsed = spark::Arguments::tokenize(argument);
            tokens.insert(tokens.end(), parsed.begin(), parsed.end());
        }

        spark::FalconCommandSender adapter(sender);
        mApp.setMainThreadId(mMainTid.load());
        mApp.dispatchCommand(adapter, tokens);
        return true;
    }

    bool managesServer() const override {
        return true;
    }

private:
    spark::SparkApplication &mApp;
    std::atomic<std::uint64_t> &mMainTid;
};

}  // namespace

class FalconSparkPlugin : public falcon::internal::Plugin {
public:
    void onLoad() override {
        LOG_INFO(LogAreaID::Server, "[FalconSpark] spark profiler loaded, server %s", FalconBuildInfo::kVersion);
    }

    bool onEnable() override {
        std::string hashError;
        const std::string sha = spark::currentExecutableSha256(hashError);
        if (sha.empty())
            LOG_WARN(LogAreaID::Server, "[FalconSpark] cannot hash the server binary: %s", hashError.c_str());

        const std::filesystem::path dataFolder = getDataFolder();
        auto config = std::make_unique<spark::SparkConfig>(dataFolder / "config.toml");
        if (!config->loadOrCreate())
            LOG_WARN(LogAreaID::Server, "[FalconSpark] config: %s", config->lastError().c_str());
        auto trustedViewers = std::make_unique<spark::TrustedViewersState>(dataFolder / "trusted-viewers.json");
        trustedViewers->load();

        mDispatcher = std::make_unique<spark::FalconDispatcher>(*this);
        mMetadata = std::make_unique<spark::FalconMetadataProvider>(getServer(), sha);
        mNotifier = std::make_unique<spark::FalconNotifier>();

        mApp = std::make_unique<spark::SparkApplication>(sha, spark::profileStorageDirectory(dataFolder),
                                                         dataFolder / "activity.json", std::move(*config),
                                                         std::move(*trustedViewers), *mDispatcher, *mMetadata,
                                                         *mNotifier);
        mApp->statistics().start();
        mApp->statistics().recordPlayerCount(static_cast<std::int64_t>(getServer().getPlayers().size()));
        mApp->enable();

        if (!registerCommand(std::make_shared<SparkCommand>(*mApp, mMainTid)))
            LOG_WARN(LogAreaID::Server, "[FalconSpark] /spark is already taken");

        // one callback per tick: spark's tick monitor, timeouts and export completion all hang off it
        FalconTask tickEntry = [](void *userData) {
            static_cast<FalconSparkPlugin *>(userData)->onTick();
        };
        mTickTaskId = getServer().getPluginManager().getScheduler().schedule(getLoadedPlugin(), tickEntry, this, 1, 1);

        falcon::setCurrentThreadName("Falcon-Main");
        mMainTid.store(currentThreadId());

        LOG_INFO(LogAreaID::Server, "[FalconSpark] enabled. Run /spark to get started.");
        return true;
    }

    void onDisable() override {
        if (mTickTaskId != 0) {
            getServer().getPluginManager().getScheduler().cancel(mTickTaskId, &getLoadedPlugin());
            mTickTaskId = 0;
        }
        if (mApp) {
            std::string error;
            if (!mApp->shutdown(error))
                LOG_ERROR(LogAreaID::Server, "[FalconSpark] shutdown: %s", error.c_str());
            std::string backendError;
            (void) mApp->shutdownProfilerBackend(backendError);
            mApp.reset();
        }
    }

private:
    void onTick() {
        if (mMainTid.load() == 0)
            mMainTid.store(currentThreadId());
        mApp->setMainThreadId(mMainTid.load());
        mApp->onTick(getServer().getLastTickMilliseconds());
    }

    std::unique_ptr<spark::SparkApplication> mApp;
    std::unique_ptr<spark::FalconDispatcher> mDispatcher;
    std::unique_ptr<spark::FalconMetadataProvider> mMetadata;
    std::unique_ptr<spark::FalconNotifier> mNotifier;
    std::atomic<std::uint64_t> mMainTid{0};
    std::uint64_t mTickTaskId = 0;
};

FALCON_INTERNAL_PLUGIN(FalconSparkPlugin)

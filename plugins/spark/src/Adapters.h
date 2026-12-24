#pragma once

#include <falcon/internal/InternalPlugin.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "application/command/command_sender.h"
#include "application/platform_capabilities.h"
#include "core/stats/ping_statistics.h"

class ServerNetworkHandler;
class CommandOrigin;

namespace spark {

// forwards command output to the Falcon command origin (console or player)
class FalconCommandSender : public CommandSender {
public:
    explicit FalconCommandSender(CommandOrigin &origin) : mOrigin(origin) {}

    std::string getName() const override {
        return mOrigin.getSenderName();
    }

    bool isPlayer() const override {
        return mOrigin.isPlayer();
    }

protected:
    void sendImpl(const std::string &message) override {
        mOrigin.sendMessage(message);
    }

    void errorImpl(const std::string &message) override {
        mOrigin.sendMessage(message);
    }

private:
    CommandOrigin &mOrigin;
};

// runs spark's background export announcements on the Falcon main thread through the plugin scheduler
class FalconDispatcher : public MainThreadDispatcher {
public:
    explicit FalconDispatcher(falcon::internal::Plugin &plugin) : mPlugin(plugin) {}

    void runOnMainThread(std::function<void()> task) override;

private:
    static void trampoline(void *userData);

    falcon::internal::Plugin &mPlugin;
};

// answers spark's health reports and profile export metadata from the Falcon server
class FalconMetadataProvider : public ProfileMetadataProvider {
public:
    FalconMetadataProvider(ServerNetworkHandler &server, std::string executableSha256);

    void gatherServerMetadata(ServerMetadata &metadata, std::int64_t now_ms) override;

    void gatherWorldMetadata(WorldInfo &world, std::string_view minecraft_version) override;

    WorldGaugeValues worldGauges() override;

    std::int64_t serverUptimeSeconds() override;

    std::int64_t playerCount() override;

    PlayerPingProvider *playerPingProvider() override {
        return &mPingProvider;
    }

private:
    class PingProvider : public PlayerPingProvider {
    public:
        explicit PingProvider(FalconMetadataProvider &owner) : mOwner(owner) {}

        std::map<std::string, int> poll() override;

    private:
        FalconMetadataProvider &mOwner;
    };

    ServerNetworkHandler &mServer;
    std::string mExecutableSha256;
    std::chrono::steady_clock::time_point mStarted;
    PingProvider mPingProvider;
};

// sends profiler results back to whoever started the session; console output goes to the log
class FalconNotifier : public ResultNotifier {
public:
    void notify(const std::string &sender_name, const std::string &text) override;
};

}  // namespace spark

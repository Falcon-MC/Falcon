#include "Adapters.h"

#include <BuildInfo.h>
#include <Core/Debug/BedrockLog.h>
#include <Falcon/Plugin/PluginManager.h>
#include <World/Actor/Player/ServerPlayer.h>
#include <falcon/Api.hpp>
#include <falcon/Player.hpp>
#include <falcon/Server.hpp>

#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Component/ActorOwnerComponent.h"
#include "core/metadata/server_properties.h"

#include <entt/entity/registry.hpp>

#include <filesystem>

namespace spark {

void FalconDispatcher::runOnMainThread(std::function<void()> task) {
    auto *stored = new std::function<void()>(std::move(task));
    FalconTask entry = [](void *userData) {
        std::unique_ptr<std::function<void()>> run(static_cast<std::function<void()> *>(userData));
        (*run)();
    };
    // period 0: runs once on the next tick of the plugin scheduler's main-thread pass
    mPlugin.getServer().getPluginManager().getScheduler().schedule(mPlugin.getLoadedPlugin(), entry, stored, 0, 0);
}

FalconMetadataProvider::FalconMetadataProvider(ServerNetworkHandler &server, std::string executableSha256)
        : mServer(server), mExecutableSha256(std::move(executableSha256)),
          mStarted(std::chrono::steady_clock::now()), mPingProvider(*this) {}

void FalconMetadataProvider::gatherServerMetadata(ServerMetadata &metadata, std::int64_t) {
    metadata.endstone_version = std::string("Falcon ") + FalconBuildInfo::kVersion + " " + FalconBuildInfo::kBranch
                                + " " + FalconBuildInfo::kConfiguration + " commit " + FalconBuildInfo::kCommitId;
    // spark's own strict allowlist (seeds, world/player names, ports and credentials
    // are excluded upstream); parses the file in the server working directory
    const auto properties = spark::parseServerProperties(std::filesystem::current_path() / "server.properties");
    if (!properties.empty()) {
        metadata.server_configurations["server.properties"] = spark::serverPropertiesToJsonString(properties);
        if (auto it = properties.find("online-mode"); it != properties.end())
            metadata.online_mode = it->second == "true" ? 2 : 1;
    }
    // recovery from onEnable runs before the host api table exists: skip the api-backed fields
    if (falcon::detail::gApi == nullptr)
        return;
    metadata.minecraft_version = FalconBuildInfo::kVersion;
    metadata.bds_executable_sha256 = mExecutableSha256;
    metadata.player_count = playerCount();
    metadata.uptime_ms = serverUptimeSeconds() * 1000;
    for (const std::string &name: falcon::Server::plugins()) {
        PluginInfo info;
        info.name = name;
        if (auto version = falcon::Server::pluginVersion(name))
            info.version = *version;
        metadata.plugins.push_back(std::move(info));
    }
}

void FalconMetadataProvider::gatherWorldMetadata(WorldInfo &world, std::string_view) {
    world.present = true;
    for (const Level *level: mServer.getLevels()) {
        const auto actors = level->getActorRegistry().view<const ActorOwnerComponent>();
        for (const auto [entity, owner]: actors.each()) {
            const Actor *actor = owner.mActor;
            if (actor == nullptr)
                continue;
            ++world.entity_counts[actor->getIdentifier()];
            ++world.total_entities;
        }
    }
}

WorldGaugeValues FalconMetadataProvider::worldGauges() {
    WorldGaugeValues gauges;
    for (const Level *level: mServer.getLevels()) {
        gauges.chunks += static_cast<int>(level->getLoadedChunkCount());
        gauges.entities += static_cast<int>(level->getActorRegistry().view<const ActorOwnerComponent>().size());
        gauges.tile_entities += static_cast<int>(level->getBlockActorCount());
    }
    gauges.tile_entities_present = true;
    return gauges;
}

std::int64_t FalconMetadataProvider::serverUptimeSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - mStarted).count();
}

std::int64_t FalconMetadataProvider::playerCount() {
    return static_cast<std::int64_t>(mServer.getPlayers().size());
}

std::map<std::string, int> FalconMetadataProvider::PingProvider::poll() {
    std::map<std::string, int> pings;
    for (auto &[id, player]: mOwner.mServer.getPlayers()) {
        if (player.isSpawned())
            pings[player.getName()] = mOwner.mServer.getNetworkHandler().getAveragePing(player.getNetworkIdentifier());
    }
    return pings;
}

void FalconNotifier::notify(const std::string &sender_name, const std::string &text) {
    // session recovery runs from onEnable, before the host api table is installed:
    // falcon::Server:: calls would deref a null api pointer, log to console instead
    if (falcon::detail::gApi == nullptr) {
        LOG_INFO(LogAreaID::Server, "[spark] %s", text.c_str());
        return;
    }
    // core singletons are not reachable from a plugin: the falcon api resolves players by name
    bool delivered = false;
    for (const falcon::Player &player: falcon::Server::onlinePlayers()) {
        if (player.name() == sender_name) {
            player.sendMessage(text);
            delivered = true;
            break;
        }
    }
    if (!delivered)
        LOG_INFO(LogAreaID::Server, "[spark] %s", text.c_str());
}

}  // namespace spark

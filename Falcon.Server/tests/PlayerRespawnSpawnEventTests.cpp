#include "Core/Event/EventBus.h"
#include "Core/Event/GameEvents.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a dead player that answers the respawn screen gets world.afterEvents.playerSpawn with initialSpawn false
    void respawnFiresPlayerSpawn(ServerNetworkHandler &server, Level &level) {
        const NetworkIdentifier id("respawn-spawn-event", 4310);
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4310).first->second;
        player.setName("Respawner");
        player.moveToLevel(level);
        player.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        std::vector<bool> spawns;
        const uint32_t subscription = server.getEventBus().after().mPlayerSpawn.subscribe(
                [&](PlayerSpawnAfterEvent &event) {
                    require(&event.mPlayer == &player, "playerSpawn fired for the wrong player");
                    spawns.push_back(event.mInitialSpawn);
                });

        RespawnPacket packet;
        packet.mState = RespawnPacket::State::ClientReady;

        // alive: nothing to respawn, so no event
        packet.handle(id, server);
        require(spawns.empty(), "playerSpawn fired for a player that was not dead");

        player.setHealth(0.0f);
        player.setDead(true);
        packet.handle(id, server);
        require(!player.isDead(), "the dead player was not respawned");
        require(spawns.size() == 1, "a respawn fired playerSpawn " + std::to_string(spawns.size()) + " times, expected 1");
        require(!spawns.front(), "a respawn fired playerSpawn with initialSpawn true");

        server.getEventBus().after().mPlayerSpawn.unsubscribe(subscription);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-respawn-spawn-event-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        ServerNetworkHandler server("Respawn spawn event", "", 1);
        Level &level = server.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        respawnFiresPlayerSpawn(server, level);
        std::cout << "respawn playerSpawn checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

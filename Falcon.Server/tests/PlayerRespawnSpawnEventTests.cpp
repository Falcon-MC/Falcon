#include "Core/Event/EventBus.h"
#include "Core/Event/GameEvents.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorFlags.h"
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

class ServerTickProbe {
public:
    static void sendData(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner._sendEntityData(player, ServerNetworkHandler::OwnFlags::WhenChanged);
    }

    static void refreshCounts(ServerNetworkHandler &server) {
        server._updatePlayerCounts();
    }

    static int authenticated(const ServerNetworkHandler &server) {
        return server.mAuthenticatedConnections.load();
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void announceSpawnedPlayers(ServerNetworkHandler &server) {
        using State = ServerPlayer::LoginState;
        const NetworkIdentifier id("joining", 4311);
        const NetworkIdentifier other("other", 4312);
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4311).first->second;
        player.setName("Joining");
        for (const State state: {State::LoggedIn, State::ResourcePacksSent, State::StartGameSent}) {
            player.setLoginState(state);
            ServerTickProbe::refreshCounts(server);
            require(server.getActivePlayerCount() == 0 && server.getAnnouncement().mCurrentPlayers == 0,
                    "discovery advertised a player still joining");
            require(ServerTickProbe::authenticated(server) == 1 && server.isServerFull(other),
                    "a player still joining lost the reserved slot");
        }

        player.setLoginState(State::Spawned);
        ServerPlayer &simulated = server.getPlayers().try_emplace(other, other, 4312).first->second;
        simulated.makeSimulated();
        simulated.setName("Simulated");
        simulated.setLoginState(State::Spawned);
        ServerTickProbe::refreshCounts(server);
        require(server.getActivePlayerCount() == 1 && server.getAnnouncement().mCurrentPlayers == 1
                        && ServerTickProbe::authenticated(server) == 1,
                "discovery did not count exactly one real player");

        server.erasePlayer(id);
        ServerTickProbe::refreshCounts(server);
        require(server.getActivePlayerCount() == 0 && ServerTickProbe::authenticated(server) == 0,
                "discovery kept a disconnected player");
        server.erasePlayer(other);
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
        // the client kept the small box of its death: it is told the size of the living one
        float width = 0.0f;
        float height = 0.0f;
        server.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::SetActorData)
                return false;
            ReadOnlyBinaryStream body(bytes);
            SetActorDataPacket data;
            data.readHeader(body);
            data.read(body, server.getCodecContext());
            for (const EntityDataEntry &entry: data.mMetadata.mEntries) {
                if (entry.mId == ActorFlags::WIDTH_DATA_ID)
                    width = entry.mFloatValue;
                else if (entry.mId == ActorFlags::HEIGHT_DATA_ID)
                    height = entry.mFloatValue;
            }
            return false;
        });
        packet.handle(id, server);
        server.getNetworkHandler().setOutboundFilter(nullptr);
        require(width == 0.6f && height == 1.8f, "a respawned player was not given its size back");
        require(!player.isDead(), "the dead player was not respawned");

        // the client never works out its own size: it is told when the pose changes it, and only then
        size_t sizes = 0;
        const auto sendData = [&] {
            sizes = 0;
            server.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
                ReadOnlyBinaryStream header(bytes);
                unsigned char sender = 0, recipient = 0;
                if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::SetActorData)
                    return false;
                ReadOnlyBinaryStream body(bytes);
                SetActorDataPacket data;
                data.readHeader(body);
                data.read(body, server.getCodecContext());
                for (const EntityDataEntry &entry: data.mMetadata.mEntries) {
                    if (entry.mId != ActorFlags::HEIGHT_DATA_ID)
                        continue;
                    height = entry.mFloatValue;
                    ++sizes;
                }
                return false;
            });
            ServerTickProbe::sendData(server, player);
            server.getNetworkHandler().setOutboundFilter(nullptr);
        };
        for (const auto &[flag, expected]: {std::pair{ActorFlag::Swimming, 0.6f}, std::pair{ActorFlag::Crawling, 0.6f},
                                            std::pair{ActorFlag::Gliding, 0.6f}, std::pair{ActorFlag::Sneaking, 1.49f}}) {
            player.getFlags().set(flag, true);
            sendData();
            require(sizes == 1 && height == expected, "a new pose did not send its height");
            sendData();
            require(sizes == 0, "a height the client knows was sent again");
            player.getFlags().set(flag, false);
            sendData();
            require(sizes == 1 && height == 1.8f, "standing up did not send the full height");
        }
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

        announceSpawnedPlayers(server);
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

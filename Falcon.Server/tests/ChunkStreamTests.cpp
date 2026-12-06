#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RequestChunkRadiusPacket.h"
#include "Server/ServerHost.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <set>
#include <string>

class ServerTickProbe {
public:
    static void nextChunkStreamTick(ServerNetworkHandler &owner) {
        ++owner.mChunkStreamTick;
    }

    static void admitChunks(ServerNetworkHandler &owner) {
        owner._admitPlayerChunks();
    }

    static uint64_t nextAdmissionPlayer(const ServerNetworkHandler &owner, Level &level) {
        return owner.mChunkAdmissions.at(&level).mNextPlayer;
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    int32_t grant(ServerNetworkHandler &handler, const NetworkIdentifier &id, ServerPlayer &player, int32_t radius) {
        RequestChunkRadiusPacket request;
        request.mRadius = radius;
        request.mMaxRadius = (int32_t) std::min(radius, 255);
        request.handle(id, handler);
        return player.getChunkStreamState().mRadius;
    }

    void populatedChunkSendsWithoutResidentNeighbours() {
        ServerNetworkHandler owner("Single populated chunk", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        const NetworkIdentifier id("stream", 500);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9000, nullptr).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setSpawnChunksReady(true);
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.0f, 100.0f, 8.0f));
        player.getChunkStreamState().mRadius = level.getViewDistance();

        ServerTickProbe::nextChunkStreamTick(owner);
        ChunkStreamHandler::tick(owner, player);
        require(player.getSentChunks().count(ChunkStreamHandler::packChunk(0, 0)) == 1,
                "fully populated centre chunk waited for its neighbours");
        require(!level.isChunkResident(1, 0), "streaming synchronously loaded a neighbour");
    }

    void saturatedGenerationGivesPlayersATurn(bool teleport) {
        const size_t capacity = ChunkWorker::MAX_OUTSTANDING_GENERATION;
        ServerNetworkHandler owner("Chunk admission", "", (int) capacity + 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.startWorkers(1);

        constexpr int32_t firstChunk = 32;
        constexpr int32_t spacing = 32;
        constexpr int32_t radius = 4;
        for (size_t index = 0; index <= capacity; ++index) {
            const NetworkIdentifier id("stream", 1000 + (uint32_t) index);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 10000 + index, nullptr).first->second;
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setSpawnChunksReady(true);
            player.moveToLevel(level);
            player.setPosition(Vector3f((float) (firstChunk + spacing * (int32_t) index) * 16.0f, 100.0f, 8.0f));
            player.getChunkStreamState().mRadius = radius;
            ChunkStreamHandler::tick(owner, player);
        }
        require(level.getChunkWorker()->getOutstandingGenerationCount() == 0,
                "preparing a view spent a generation slot outside the admission pass");

        ServerPlayer &priority = owner.getPlayers().at(NetworkIdentifier("stream", 1000 + (uint32_t) capacity - 1));
        ServerPlayer &nextPriority = owner.getPlayers().at(NetworkIdentifier("stream", 1000 + (uint32_t) capacity));
        if (teleport) {
            ChunkStreamHandler::handleTeleport(owner, priority);
            ChunkStreamHandler::handleTeleport(owner, nextPriority);
        } else {
            priority.setLoginState(ServerPlayer::LoginState::StartGameSent);
            nextPriority.setLoginState(ServerPlayer::LoginState::StartGameSent);
            priority.setSpawnChunksReady(false);
            nextPriority.setSpawnChunksReady(false);
        }
        require(level.getChunkWorker()->getOutstandingGenerationCount() == 0,
                "preparing a priority view spent a generation slot outside the admission pass");

        // completed tasks keep their credits until drained, even if the worker finishes during admission
        ServerTickProbe::nextChunkStreamTick(owner);
        ServerTickProbe::nextChunkStreamTick(owner);
        ServerTickProbe::admitChunks(owner);
        require(level.getChunkWorker()->getOutstandingGenerationCount() == capacity,
                "the admission pass did not fill the available generation slots");
        for (size_t index = 0; index <= capacity; ++index) {
            const int32_t center = firstChunk + spacing * (int32_t) index;
            require(level.isChunkRequested(center, 0) == (index < 2 || index == capacity - 1),
                    "only one priority view joins the centres requested by the regular turns");
        }
        require(ServerTickProbe::nextAdmissionPlayer(owner, level) == 10001,
                "the partially used turn must keep its place when workers run out of credits");
        level.closeStorage();
    }

    void completedChunkPassesUnrequestedCentre() {
        ServerNetworkHandler owner("Chunk completion", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const NetworkIdentifier id("stream", 600);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9200, nullptr).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setSpawnChunksReady(true);
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.0f, 100.0f, 8.0f));

        ChunkStreamState &state = player.getChunkStreamState();
        state.mRadius = 4;
        ChunkStreamHandler::tick(owner, player);
        const int64_t centre = ChunkStreamHandler::packChunk(0, 0);
        const int64_t farther = ChunkStreamHandler::packChunk(0, 1);
        state.mSendQueue = {centre};
        state.mWaitingForLoad = {farther};
        level.insertChunk(LevelChunk(0, 1)).setPopulated(true);
        ServerTickProbe::nextChunkStreamTick(owner);
        ChunkStreamHandler::tick(owner, player);

        require(player.getSentChunks().contains(farther), "the missing centre stalled a completed chunk");
        require(!level.isChunkRequested(0, 0), "collecting completions used a generation slot");
    }

    void anEvictedReadyChunkWaitsToLoadAgain() {
        ServerNetworkHandler owner("Chunk eviction", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const NetworkIdentifier id("stream", 700);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9300, nullptr).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setSpawnChunksReady(true);
        player.moveToLevel(level);
        player.setPosition(Vector3f(8.0f, 100.0f, 8.0f));

        const int64_t centre = ChunkStreamHandler::packChunk(0, 0);
        ChunkStreamState &state = player.getChunkStreamState();
        state.mLastLoaderChunk = centre;
        state.mInRadius.insert(centre);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        state.mReadyToSend.push_back(centre);
        level.dropChunk(0, 0);

        ChunkStreamHandler::tick(owner, player);
        require(!level.isChunkResident(0, 0), "sending a ready entry loaded an evicted chunk synchronously");
        require(player.getSentChunks().empty(), "a missing chunk was marked sent");
        require(state.mSendQueue.size() == 1 && state.mSendQueue.front() == centre,
                "the evicted chunk was not returned to the load queue");

        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        ServerTickProbe::nextChunkStreamTick(owner);
        ChunkStreamHandler::tick(owner, player);
        require(player.getSentChunks().contains(centre), "the chunk was not sent after it loaded again");
    }

    // a player crossing chunks while some wait to be sent: each one goes out once
    void flyingSendsEachChunkOnce() {
        ServerNetworkHandler owner("Chunk stream", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const int32_t radius = level.getViewDistance();
        const int32_t steps = 20;
        for (int32_t x = -radius - 2; x <= steps + radius + 2; x++) {
            for (int32_t z = -radius - 2; z <= radius + 2; z++)
                level.insertChunk(LevelChunk(x, z)).setPopulated(true);
        }

        // enough players online that each one gets the smallest send budget, short of the view
        ServerPlayer *flyer = nullptr;
        for (uint32_t i = 0; i < 40; i++) {
            const NetworkIdentifier id("stream", 100 + i);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 5000 + i, nullptr).first->second;
            if (i == 0)
                flyer = &player;
        }
        flyer->setName("Flyer");
        flyer->setLoginState(ServerPlayer::LoginState::Spawned);
        flyer->setSpawnChunksReady(true);
        flyer->moveToLevel(level);
        flyer->getChunkStreamState().mRadius = radius;

        std::set<int64_t> crossed;
        for (int32_t step = 0; step <= steps; step++) {
            flyer->setPosition(Vector3f((float) step * 16.0f + 8.0f, 100.0f, 8.0f));
            for (int32_t dx = -radius; dx <= radius; dx++) {
                for (int32_t dz = -radius; dz <= radius; dz++) {
                    if (dx * dx + dz * dz <= radius * radius)
                        crossed.insert(ChunkStreamHandler::packChunk(step + dx, dz));
                }
            }
            ServerTickProbe::nextChunkStreamTick(owner);
            ChunkStreamHandler::tick(owner, *flyer);
        }
        require(flyer->getSentChunkCount() > 0, "no chunk was sent to the flying player");
        require(flyer->getSentChunkCount() <= crossed.size(),
                "a chunk was sent twice: " + std::to_string(flyer->getSentChunkCount()) + " sends for "
                        + std::to_string(crossed.size()) + " chunks crossed");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path root =
            std::filesystem::temp_directory_path()
            / ("falcon-chunk-stream-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(root);
        ServerHost host;
        require(host.acquire(), "could not acquire the host");
        ServerPaths::setRoot(root);
        ServerHostOptions options;
        options.bindAddress = "127.0.0.1";
        options.portOverride = 0;
        options.plugins = false;
        options.properties = {{"level-name", "World"},          {"level-seed", "1"},
                              {"max-threads", "1"},             {"online-mode", "false"},
                              {"network-encryption", "false"}, {"view-distance", "32"},
                              {"tick-distance", "4"},           {"auto-compaction-interval", "0"}};
        require(host.start(options), "could not start the host");
        ServerNetworkHandler &handler = host.getHandler();
        require(handler.getLevel().getViewDistance() == 32, "view-distance 32 was cut down");

        const NetworkIdentifier id("radius", 1);
        ServerPlayer &player = handler.getPlayers().try_emplace(id, id, 9999, nullptr).first->second;
        player.setName("RadiusPlayer");
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.moveToLevel(handler.getLevel());

        // the game grants what is asked, between 5 chunks and view-distance
        require(grant(handler, id, player, 32) == 32, "a 32 chunk request under view-distance 32 was cut down");
        require(grant(handler, id, player, 20) == 20, "a 20 chunk request was not granted as asked");
        require(grant(handler, id, player, 64) == 32, "a request beyond view-distance was not brought back to it");
        require(grant(handler, id, player, 2) == 5, "a request under 5 chunks was not raised to 5");
        flyingSendsEachChunkOnce();
        populatedChunkSendsWithoutResidentNeighbours();
        saturatedGenerationGivesPlayersATurn(false);
        saturatedGenerationGivesPlayersATurn(true);
        completedChunkPassesUnrequestedCentre();
        anEvictedReadyChunkWaitsToLoadAgain();
        std::cout << "chunk stream checks passed\n";
        host.stop();
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    return result;
}

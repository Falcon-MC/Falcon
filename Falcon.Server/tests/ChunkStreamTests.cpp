#include "Core/Event/EventBus.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "Protocol/Packets/ChangeDimensionPacket.h"
#include "Protocol/Packets/LevelChunkPacket.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/NetworkChunkPublisherUpdatePacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/RequestChunkRadiusPacket.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/Commands/TeleportCommand.h"
#include "Server/Commands/WorldCommand.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerHost.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <set>
#include <string>
#include <vector>

class ServerTickProbe {
public:
    static void nextChunkStreamTick(ServerNetworkHandler &owner) {
        ++owner.mChunkStreamTick;
    }

    static void tickPlayer(ServerNetworkHandler &owner, ServerPlayer &player) {
        nextChunkStreamTick(owner);
        owner._tickPlayer(player);
    }

    static void admitChunks(ServerNetworkHandler &owner) {
        owner._admitPlayerChunks();
    }

    static void updateJoinBurst(ServerNetworkHandler &owner) {
        owner._updateJoinBurst();
    }

    static Tag savePlayer(ServerNetworkHandler &owner, const ServerPlayer &player) {
        return owner._writePlayerData(player);
    }

    static void loadPlayer(ServerNetworkHandler &owner, ServerPlayer &player) {
        owner._loadPlayerData(player);
    }

    static void queueJoinWarmup(ServerNetworkHandler &owner, const ServerPlayer &player) {
        owner._queueJoinWarmup(player);
    }

    static size_t tickJoinWarmups(ServerNetworkHandler &owner) {
        owner._tickJoinWarmups();
        return owner.mJoinWarmups.size();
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

    class RecordingOrigin : public ServerCommandOrigin {
    public:
        explicit RecordingOrigin(ServerNetworkHandler &owner) : ServerCommandOrigin(&owner) {}

        void sendMessage(const std::string &message) override {
            mMessages.push_back(message);
        }

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            mTranslation = key;
            mParameters = parameters;
        }

        std::vector<std::string> mMessages;
        std::string mTranslation;
        std::vector<std::string> mParameters;
    };

    int32_t grant(ServerNetworkHandler &handler, const NetworkIdentifier &id, ServerPlayer &player, int32_t radius) {
        RequestChunkRadiusPacket request;
        request.mRadius = radius;
        request.mMaxRadius = (int32_t) std::min(radius, 255);
        request.handle(id, handler);
        return player.getChunkStreamState().mRadius;
    }

    void transferBetweenWorlds(ServerNetworkHandler &owner) {
        // whole chunks: the blocks in the packet tell the two worlds apart
        PropertiesSettings settings = owner.getProperties();
        settings.setProperty("sub-chunk-requests-enabled", "false");
        owner.setProperties(settings);

        World *world = owner.loadWorld("Second", true, 2);
        require(world != nullptr, "could not load the destination world");
        Level &source = owner.getLevel();
        Level &destination = world->getOverworld();
        destination.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        destination.setBlock(Vector3i(8, 99, 8), VanillaBlocks::fromIdentifier("minecraft:diamond_block")->toBlockState(),
                             false);

        const NetworkIdentifier id("world-transfer", 910), oldViewerId("world-transfer", 911);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9100, nullptr).first->second;
        ServerPlayer &oldViewer = owner.getPlayers().try_emplace(oldViewerId, oldViewerId, 9101, nullptr).first->second;
        const Vector3f position(8.0f, 100.0f, 8.0f);
        for (ServerPlayer *participant: {&player, &oldViewer}) {
            participant->moveToLevel(source);
            participant->setPosition(position);
            participant->setLoginState(ServerPlayer::LoginState::Spawned);
        }
        player.setSpawnChunksReady(true);
        player.getChunkStreamState().mRadius = 5;
        player.rememberSentChunk(ChunkStreamHandler::packChunk(0, 0));
        player.getVisiblePlayers().insert(oldViewer.getRuntimeId());
        oldViewer.getVisiblePlayers().insert(player.getRuntimeId());

        const auto &context = owner.getCodecContext(id);
        const std::string expectedTerrain = destination.getChunkData(0, 0, context.getBlockNetworkIds());
        require(!expectedTerrain.empty(), "the destination test chunk was empty");
        std::vector<int32_t> dimensionChanges;
        size_t acknowledged = 0;
        bool chunksBeforeAck = false;
        size_t dimensionChunks = 0;
        bool moved = false;
        bool published = false;
        bool resentTerrain = false;
        bool removedOldViewer = false;
        bool removedFromOldViewer = false;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &target, std::string &bytes) {
            ReadOnlyBinaryStream stream(bytes);
            unsigned char sender = 0, recipient = 0;
            const MinecraftPacketIds packetId = Packet::peekId(stream, sender, recipient);
            if (packetId == MinecraftPacketIds::RemoveActor) {
                RemoveActorPacket packet;
                packet.read(stream, context);
                removedOldViewer |= target == id && packet.mUniqueActorId == oldViewer.getUniqueId();
                removedFromOldViewer |= target == oldViewerId && packet.mUniqueActorId == player.getUniqueId();
            }
            if (!(target == id))
                return false;
            if (packetId == MinecraftPacketIds::ChangeDimension) {
                ChangeDimensionPacket packet;
                packet.read(stream, context);
                dimensionChanges.push_back(packet.mDimension);
            } else if (packetId == MinecraftPacketIds::PlayerAction) {
                PlayerActionPacket packet;
                packet.read(stream, context);
                acknowledged += packet.mAction == PlayerActionType::DimensionChangeSuccess
                                && packet.mRuntimeActorId == (int64_t) player.getRuntimeId()
                                && !dimensionChanges.empty();
            } else if (packetId == MinecraftPacketIds::MovePlayer) {
                MovePlayerPacket packet;
                packet.read(stream, context);
                moved = packet.mMode == MovePlayerMode::Teleport && packet.mPosition.x == position.x
                        && packet.mPosition.z == position.z;
            } else if (packetId == MinecraftPacketIds::NetworkChunkPublisherUpdate) {
                NetworkChunkPublisherUpdatePacket packet;
                packet.read(stream, context);
                published = packet.mRadius == 5 * 16;
            } else if (packetId == MinecraftPacketIds::LevelChunk) {
                LevelChunkPacket packet;
                packet.read(stream, context);
                chunksBeforeAck |= packet.mDimension == 1 && acknowledged == 0;
                dimensionChunks += packet.mDimension == 1;
                if (packet.mChunkX == 0 && packet.mChunkZ == 0)
                    resentTerrain = published && packet.mDimension == 0 && packet.mData.starts_with(expectedTerrain);
            }
            return false;
        });

        owner.changePlayerLevel(player, destination, position);
        const bool realTeleport = player.isIn(destination) && player.hasSpawnChunksReady()
                                  && !player.isAwaitingDimensionAck() && dimensionChanges.empty() && moved;
        const bool viewsCleared = player.getVisiblePlayers().empty() && oldViewer.getVisiblePlayers().empty()
                                  && removedOldViewer && removedFromOldViewer;
        const bool sentDestination = resentTerrain && acknowledged == 0;
        owner.changePlayerDimension(player, DimensionType::Nether, position);
        const bool waitsForDimension = player.getDimension() == DimensionType::Nether && player.isAwaitingDimensionAck();
        // the client answers once it has the terrain, rarely built by then
        const size_t builtBefore = dimensionChunks;
        owner.getLevelFor(player).insertChunk(LevelChunk(0, 0)).setPopulated(true);
        ServerTickProbe::tickPlayer(owner, player);
        const bool streamedWhileWaiting = player.isAwaitingDimensionAck() && builtBefore == 0 && dimensionChunks != 0;
        owner.onPlayerDimensionChangeAck(player);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(realTeleport, "same-dimension world transfer entered the dimension transition");
        require(viewsCleared, "the previous world kept players visible across the transfer");
        require(sentDestination, "the destination chunk was not sent at the already-loaded coordinates");
        require(waitsForDimension && !player.isAwaitingDimensionAck() && dimensionChanges == std::vector<int32_t>{1},
                "a real dimension change lost its acknowledgement");
        require(acknowledged == 1 && !chunksBeforeAck, "the client was not told that the dimension change starts");
        require(streamedWhileWaiting, "the terrain of the dimension waited for the answer the client gives after it");
    }

    void returningToTerrainOriginRefreshesOnlyForeignChunks() {
        ServerNetworkHandler owner("World transfer with client generation", "", 1);
        PropertiesSettings settings = owner.getProperties();
        settings.setProperty("client-side-chunk-generation-enabled", "true");
        settings.setProperty("client-side-chunk-generation-server-structures", "");
        settings.setProperty("tick-distance", "4");
        owner.setProperties(settings);

        Level &source = owner.getWorlds().add("OriginGenerated", 14, 1).getOverworld();
        Level &foreign = owner.getWorlds().add("SecondGenerated", 14, 2).getOverworld();

        const NetworkIdentifier id("world-transfer-client-generation", 912);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9120, nullptr).first->second;
        const Vector3f position(16008.0f, 100.0f, 16008.0f);
        const int64_t foreignChunk = ChunkStreamHandler::packChunk(1012, 1000);
        const int64_t freshChunk = ChunkStreamHandler::packChunk(1013, 1000);
        player.moveToLevel(source);
        player.setPosition(position);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setSpawnChunksReady(true);
        player.setServerBuildRatio(0.0f);
        ChunkStreamState &stream = player.getChunkStreamState();
        stream.mRadius = 14;

        owner.changePlayerLevel(player, foreign, position);
        ChunkStreamHandler::dropPendingChunks(stream);
        stream.mSendQueue = {foreignChunk};
        ChunkStreamHandler::admitQueuedChunks(owner, player, 0);
        require(stream.mSendQueue == std::vector<int64_t>{foreignChunk},
                "the foreign world left an outer chunk to the login seed");
        player.rememberSentChunk(foreignChunk);

        owner.changePlayerLevel(player, source, position);
        require(stream.mTerrainRefresh.contains(foreignChunk),
                "the return should refresh just the chunks previously sent from the foreign world");
        require(!source.isChunkPopulated(1012, 1000), "the return did not exercise a cold chunk");

        ChunkStreamHandler::dropPendingChunks(stream);
        stream.mSendQueue = {freshChunk};
        ChunkStreamHandler::admitQueuedChunks(owner, player, 0);
        require(stream.mClientBuilt == std::vector<int64_t>{freshChunk},
                "the server kept building untouched outer chunks after the return");

        stream.mSendQueue = {foreignChunk};
        ChunkStreamHandler::admitQueuedChunks(owner, player, 0);
        require(stream.mSendQueue == std::vector<int64_t>{foreignChunk},
                "the client was allowed to reuse a cold, previously foreign chunk");

        source.insertChunk(LevelChunk(1012, 1000)).setPopulated(true);
        ServerTickProbe::nextChunkStreamTick(owner);
        ChunkStreamHandler::tick(owner, player);
        require(player.getSentChunks().contains(foreignChunk) && stream.mTerrainRefresh.empty(),
                "the server did not replace the foreign chunk with terrain from the login world");
    }

    void teleportCommandsRespectWorldChangeVeto() {
        ServerNetworkHandler owner("World teleport commands", "", 1);
        Level &source = owner.getLevel();
        World &world = owner.getWorlds().add("CommandDestination", 5, 2);
        Level &destination = world.getOverworld();
        destination.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        destination.setSpawnPosition(Vector3i(7, 100, 8));
        destination.setBlockState(7, 99, 8, VanillaBlocks::STONE().toBlockState());
        const NetworkIdentifier travellerId("traveller", 913), targetId("target", 914);
        ServerPlayer &traveller = owner.getPlayers().try_emplace(travellerId, travellerId, 9130).first->second;
        ServerPlayer &target = owner.getPlayers().try_emplace(targetId, targetId, 9140).first->second;
        const Vector3f departure(2.5f, 100.0f, 2.5f);
        const Vector3f arrival(8.5f, 100.0f, 8.5f);
        traveller.setName("Traveller");
        traveller.moveToLevel(source);
        traveller.setPosition(departure);
        traveller.setLoginState(ServerPlayer::LoginState::Spawned);
        target.setName("Destination");
        target.moveToLevel(destination);
        target.setPosition(arrival);
        target.setLoginState(ServerPlayer::LoginState::Spawned);

        RecordingOrigin origin(owner);
        TeleportCommand tp(owner);
        WorldCommand worldCommand(owner);
        bool cancel = true;
        const Vector3f redirected(4.5f, 100.0f, 6.5f);
        auto &worldChange = owner.getEventBus().before().mPlayerChangeWorld;
        const uint32_t worldSubscription = worldChange.subscribe([&](PlayerLevelChangeBeforeEvent &event) {
            require(&event.mPlayer == &traveller && &event.mDestination == &destination,
                    "the teleport asked to change the wrong player or world");
            event.setCancelled(cancel);
            event.mPosition = redirected;
        });
        auto &teleport = owner.getEventBus().before().mActorTeleport;
        const uint32_t teleportSubscription = teleport.subscribe([&](ActorTeleportBeforeEvent &event) {
            event.mDestination = &destination;
        });

        require(!worldCommand.execute(origin, {"tp", world.getName(), "Traveller"}) && origin.mMessages.empty(),
                "world tp reported success after the world change was refused");
        require(!tp.execute(origin, {"Traveller", "Destination"}) && origin.mTranslation.empty(),
                "tp to a player reported success after the world change was refused");
        require(!tp.execute(origin, {"Traveller", "3", "100", "3"}) && origin.mTranslation.empty(),
                "tp to coordinates reported success after the world change was refused");
        require(traveller.isIn(source) && traveller.getPosition() == departure, "a refused teleport moved the player");

        cancel = false;
        require(tp.execute(origin, {"Traveller", "3", "100", "3"}) && traveller.isIn(destination)
                        && traveller.getPosition() == redirected
                        && origin.mTranslation == "commands.tp.success.coordinates"
                        && origin.mParameters == std::vector<std::string>{"Traveller", "4.50", "100.00", "6.50"},
                "tp to coordinates did not report the final position after the world change");
        traveller.moveToLevel(source);
        require(tp.execute(origin, {"Traveller", "Destination"}) && traveller.isIn(destination)
                        && origin.mTranslation == "commands.tp.success",
                "tp to a player did not succeed when allowed");
        traveller.moveToLevel(source);
        require(worldCommand.execute(origin, {"tp", world.getName(), "Traveller"}) && traveller.isIn(destination)
                        && origin.mMessages.size() == 1,
                "world tp did not succeed when allowed");
        worldChange.unsubscribe(worldSubscription);
        teleport.unsubscribe(teleportSubscription);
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

    void loginAfterWorldReplacement() {
        ServerNetworkHandler owner("World replacement", "", 1);
        World &world = owner.getWorlds().add("Replacement", 4, -6712010546700842132LL);
        Level &level = world.getOverworld();
        require(level.openStorage(ServerPaths::file("worlds")), "could not generate the replacement world");
        const Vector3f spawn = level.getSpawnPositionForPlayer();
        const int32_t x = (int32_t) std::floor(spawn.x), z = (int32_t) std::floor(spawn.z);
        require(level.isStandable(x, (int32_t) spawn.y, z), "the replacement world has no room at spawn");
        const Vector3f place(spawn.x + 4.0f, spawn.y + 10.0f, spawn.z);
        const NetworkIdentifier id("replacement", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9301, nullptr).first->second;
        player.setName("Returning");
        player.initializeAttributes();
        player.moveToLevel(level);
        player.setPosition(place);
        player.setMotion(Vector3f(0.0f, -1.0f, 0.0f));
        player.setSpawnPosition(Vector3i(x + 4, (int32_t) place.y, z), DimensionType::Overworld, world.getName());
        Tag data = ServerTickProbe::savePlayer(owner, player);
        const auto reload = [&]() {
            require(owner.getPlayerDataProvider().savePlayerData(player.getName(), "", data), "save failed");
            ServerTickProbe::loadPlayer(owner, player);
        };
        reload();
        require(player.getPosition() == place && player.hasSpawnPoint(), "login lost a valid saved position");

        require(data.getLong(PlayerDataProvider::TAG_LEVEL_SEED) == world.getSeed(), "missing saved seed");
        data.putLong(PlayerDataProvider::TAG_LEVEL_SEED, 1234);
        reload();
        require(player.isIn(level) && player.getPosition() == spawn && player.getMotion() == Vector3f()
                        && !player.hasSpawnPoint(),
                "login kept the position, motion or spawn point of a replaced world");

        data.remove(PlayerDataProvider::TAG_LEVEL_SEED);
        reload();
        require(player.getPosition() == place, "login moved a player with a safe older save");
        const BlockState stone = VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState();
        level.setBlock(Vector3i(x + 4, (int32_t) place.y, z), stone, false);
        level.setBlock(Vector3i(x + 4, (int32_t) place.y + 1, z), stone, false);
        reload();
        require(player.getPosition() == spawn, "an older save left a player inside stone");
        level.closeStorage();
    }

    void loginBuildsTheChunksOfTheSavedPlace() {
        ServerNetworkHandler owner("Join warm-up", "", 2);
        World &world = owner.getWorlds().add("Far view", 10, 1);
        Level &level = world.getOverworld();
        level.startWorkers(1);

        Tag data = Tag::ofCompound();
        data.putString(ServerPlayer::TAG_LEVEL, world.getName());
        data.put("Pos", Tag::ofList(Tag::Type::Float, {Tag::ofFloat(-4000.5f), Tag::ofFloat(80.0f),
                                                       Tag::ofFloat(6400.5f)}));
        // yaw 0 looks at the chunks of a higher z
        data.put("Rotation", Tag::ofList(Tag::Type::Float, {Tag::ofFloat(0.0f), Tag::ofFloat(0.0f)}));
        require(owner.getPlayerDataProvider().savePlayerData("Returning", "", data), "could not save the player");

        const NetworkIdentifier id("join-warmup", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 9300, nullptr).first->second;
        player.setName("Returning");
        player.setLoginState(ServerPlayer::LoginState::LoggedIn);
        ServerTickProbe::queueJoinWarmup(owner, player);

        const int32_t chunkX = -251, chunkZ = 400;
        const std::vector<int64_t> chunks =
                ChunkStreamHandler::spawnChunks(chunkX, chunkZ, 0.0f, level.getViewDistance());
        require(chunks.size() == ChunkStreamHandler::SPAWN_CHUNK_COUNT
                        && chunks.front() == ChunkStreamHandler::packChunk(chunkX, chunkZ),
                "the first chunk sent is not the player's own");
        require(ChunkStreamHandler::unpackChunkZ(chunks.back()) > chunkZ, "the chunks in front do not come first");
        // completed tasks keep their credits until drained, even if the worker already finished some
        const size_t half = ChunkWorker::MAX_OUTSTANDING_GENERATION / 2;
        require(level.getChunkWorker()->getOutstandingGenerationCount() == half,
                "a login did not leave half the workers' queue to the players already in");
        for (size_t index = 0; index < chunks.size(); ++index)
            require(level.isChunkRequested(ChunkStreamHandler::unpackChunkX(chunks[index]),
                                           ChunkStreamHandler::unpackChunkZ(chunks[index]))
                            == (index < half),
                    "the chunks asked at the login are not the first ones sent");

        require(ServerTickProbe::tickJoinWarmups(owner) == 1, "the other chunks were forgotten");
        player.setLoginState(ServerPlayer::LoginState::StartGameSent);
        require(ServerTickProbe::tickJoinWarmups(owner) == 0, "the warm-up went on beside the player's own stream");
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

    // a player joining alone leaves the others their chunks; only a crowd takes them for its spawn
    void onlyACrowdJoiningSlowsTheOthers() {
        ServerNetworkHandler owner("Join burst", "", 100);
        ServerPlayer *joining = nullptr;
        for (uint32_t count = 1; count <= ChunkStreamHandler::JOIN_BURST_PLAYERS; ++count) {
            const NetworkIdentifier id("joining", count);
            joining = &owner.getPlayers().try_emplace(id, id, 6000 + count, nullptr).first->second;
            joining->setLoginState(ServerPlayer::LoginState::LoggedIn);
            joining->setLoggedInTick(owner.getCurrentTick());
            ServerTickProbe::updateJoinBurst(owner);
            require(owner.isJoinBurst() == (count == ChunkStreamHandler::JOIN_BURST_PLAYERS),
                    std::to_string(count) + " players joining together were not told apart from a crowd");
        }

        joining->setSpawnChunksReady(true);
        ServerTickProbe::updateJoinBurst(owner);
        require(!owner.isJoinBurst(), "a player with its spawn chunks still slowed the others");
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
        transferBetweenWorlds(handler);
        teleportCommandsRespectWorldChangeVeto();
        returningToTerrainOriginRefreshesOnlyForeignChunks();
        onlyACrowdJoiningSlowsTheOthers();
        flyingSendsEachChunkOnce();
        populatedChunkSendsWithoutResidentNeighbours();
        saturatedGenerationGivesPlayersATurn(false);
        saturatedGenerationGivesPlayersATurn(true);
        completedChunkPassesUnrequestedCentre();
        loginAfterWorldReplacement();
        loginBuildsTheChunksOfTheSavedPlace();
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

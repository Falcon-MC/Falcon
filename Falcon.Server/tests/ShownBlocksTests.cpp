#include "Core/Utility/BinaryStream.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/PlayerMovementSimulator.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const int32_t FLOOR_Y = 79;
    const float FEET_Y = 80.0f;
    const int32_t WALL_Z = 5;
    const float WALK_START_Z = 2.5f;
    const char *GLASS = "minecraft:glass";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Shown blocks", "", 1};
        Level &mLevel = simulatedLevel(mOwner);
        const FalconServerApi &mApi = PluginServerApi::get();

        // new properties close the worlds and open them again: a level taken before them is gone
        static Level &simulatedLevel(ServerNetworkHandler &owner) {
            PropertiesSettings settings;
            settings.setProperty("movement-simulation", "true");
            settings.setProperty("level-seed", "1");
            owner.setProperties(settings);
            return owner.getWorlds().getDefault().getOverworld();
        }

        Arena() {
            for (int32_t x = -1; x <= 1; ++x) {
                for (int32_t z = -1; z <= 1; ++z) {
                    mLevel.dropChunk(x, z);
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            mLevel.getBlockActors().loadChunk(0, 0, {}, mOwner.getCodecContext());
            for (int32_t x = 0; x < 16; ++x) {
                for (int32_t z = 0; z < 16; ++z)
                    mLevel.setBlockState(x, FLOOR_Y, z, BlockState("minecraft:stone"));
            }
        }

        ServerPlayer &join(const std::string &name, uint64_t runtimeId, float x) {
            const NetworkIdentifier id(name, runtimeId);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.setName(name);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.rememberSentChunk(ChunkStreamHandler::packChunk(0, 0));
            place(player, Vector3f(x, FEET_Y, WALK_START_Z));
            return player;
        }

        static void place(ServerPlayer &player, const Vector3f &feet) {
            player.setPosition(feet);
            player.clearMovementSimulation();
            player.setOnGround(true);
        }

        void send(ServerPlayer &player, const Packet &packet) {
            BinaryStream stream;
            packet.write(stream, mOwner.getCodecContext());
            const std::string body = stream.getBuffer();
            require(mApi.playerSendPacket(reinterpret_cast<FalconPlayer *>(&player), (uint32_t) packet.getId(),
                                          reinterpret_cast<const uint8_t *>(body.data()), (uint32_t) body.size()) == 1,
                    "the plugin packet was refused");
            // the client has the block from here on
            player.getAcknowledgements().acknowledgeAll();
        }

        void show(ServerPlayer &player, const Vector3i &position, const char *block, uint32_t layer = 0) {
            UpdateBlockPacket update;
            update.mBlockPosition = position;
            update.mRuntimeId = mApi.serverBlockNetworkId(block, nullptr);
            update.mDataLayer = layer;
            require(update.mRuntimeId != 0, "the block has no network id");
            send(player, update);
        }

        // the reports repeat the start of each input: with no acceptance budget only the server's physics move it
        void move(ServerPlayer &player, float forward, int ticks) {
            for (int tick = 0; tick < ticks; ++tick) {
                player.getMovementValidator().reset();
                PlayerAuthInputPacket packet;
                packet.mTick = 1;
                packet.mMotionY = forward;
                Vector3f feet = player.getPosition();
                PlayerMovementSimulator::apply(mOwner, player.getNetworkIdentifier(), player, packet, feet, false);
                require(player.hasSimulatedPosition(), "the input was not simulated");
                player.setPosition(feet);
            }
        }
    };

    bool stoppedAtWall(const ServerPlayer &player) {
        const float z = player.getPosition().z;
        return z > (float) WALL_Z - 0.5f && z < (float) WALL_Z - 0.299f;
    }

    void shownWallStopsItsViewerOnly() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        ServerPlayer &other = arena.join("other", 8002, 8.5f);
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t y = 80; y <= 81; ++y)
                arena.show(viewer, Vector3i(x, y, WALL_Z), GLASS);
        }

        arena.move(viewer, 1.0f, 40);
        arena.move(other, 1.0f, 40);
        require(stoppedAtWall(viewer), "the glass the client shows did not stop its player");
        require(other.getPosition().z > (float) WALL_Z + 1.0f, "a block shown to one player stopped another");
        require(arena.mLevel.getBlockState(2, 80, WALL_Z).mName == BlockNames::AIR, "the shown block entered the world");
    }

    void shownAirOpensRealWall() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        ServerPlayer &other = arena.join("other", 8002, 8.5f);
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t y = 80; y <= 81; ++y) {
                arena.mLevel.setBlockState(x, y, WALL_Z, BlockState("minecraft:stone"));
                arena.show(viewer, Vector3i(x, y, WALL_Z), "minecraft:air");
            }
        }

        arena.move(viewer, 1.0f, 40);
        arena.move(other, 1.0f, 40);
        require(viewer.getPosition().z > (float) WALL_Z + 1.0f, "a wall the client doesn't show stopped its player");
        require(stoppedAtWall(other), "the wall let a player through that sees it");
    }

    void shownFloorHoldsItsViewer() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        ServerPlayer &other = arena.join("other", 8002, 2.5f);
        arena.show(viewer, Vector3i(2, 89, 2), GLASS);
        const Vector3f feet(2.5f, 90.0f, 2.5f);
        Arena::place(viewer, feet);
        Arena::place(other, feet);

        require(MovementHandler::checkGroundState(arena.mLevel, feet, &viewer), "no ground on a shown block");
        require(!MovementHandler::checkGroundState(arena.mLevel, feet, &other)
                        && !MovementHandler::checkGroundState(arena.mLevel, feet),
                "a block shown to one player is ground for the others");
        arena.move(viewer, 0.0f, 10);
        arena.move(other, 0.0f, 10);
        require(viewer.getPosition().y == 90.0f && viewer.isSimulatedOnGround(), "the player fell through a shown block");
        require(other.getPosition().y < 89.0f, "a player stands on a block it is not shown");
    }

    void realBlocksReplaceShownOnes() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        const ShownBlocks &shown = viewer.getShownBlocks();
        const Vector3i position(2, 80, WALL_Z);

        arena.show(viewer, position, GLASS);
        require(shown.size() == 1 && shown.find(2, 80, WALL_Z) != nullptr
                        && shown.find(2, 80, WALL_Z)->mName == GLASS,
                "the shown block was not kept");
        arena.show(viewer, position, "minecraft:air");
        require(shown.isEmpty(), "a plugin putting the real block back left the shown one");

        arena.show(viewer, position, GLASS);
        BlockActionHandler::broadcastBlockUpdate(arena.mOwner, arena.mLevel, position, BlockState("minecraft:air"));
        require(shown.isEmpty(), "the real block broadcast to the client left the shown one");
        arena.move(viewer, 1.0f, 40);
        require(viewer.getPosition().z > (float) WALL_Z + 1.0f, "a forgotten block still stops the player");

        arena.show(viewer, position, GLASS);
        viewer.rememberSentChunk(ChunkStreamHandler::packChunk(0, 0));
        require(shown.isEmpty(), "sending the chunk again left the shown block");
        arena.show(viewer, position, GLASS);
        viewer.resetChunkStreaming();
        require(shown.isEmpty(), "changing the world left the shown block");
        arena.show(viewer, position, GLASS);
        require(shown.isEmpty(), "a block was kept in a chunk the client doesn't have");
    }

    void shownBlocksInOnePacket() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        const ShownBlocks &shown = viewer.getShownBlocks();
        UpdateSubChunkBlocksPacket update;
        update.mPosition = Vector3i(0, 80, 0);
        BlockChangeEntry entry;
        entry.mRuntimeId = arena.mApi.serverBlockNetworkId(GLASS, nullptr);
        for (int32_t y = 80; y <= 81; ++y) {
            entry.mPosition = Vector3i(4, y, 4);
            update.mStandardBlocks.push_back(entry);
        }
        entry.mPosition = Vector3i(6, 80, 6);
        entry.mRuntimeId = arena.mApi.serverBlockNetworkId("minecraft:water", nullptr);
        update.mExtraBlocks.push_back(entry);
        arena.send(viewer, update);
        require(shown.size() == 3 && shown.find(4, 80, 4) != nullptr && shown.find(4, 81, 4) != nullptr,
                "a packet of several blocks was not followed");
        require(shown.find(6, 80, 6) == nullptr && shown.find(6, 80, 6, 1) != nullptr,
                "the water layer was taken for the block layer");
    }

    void pluginsShowBlocksByName() {
        Arena arena;
        ServerPlayer &viewer = arena.join("viewer", 8001, 2.5f);
        const ShownBlocks &shown = viewer.getShownBlocks();
        FalconPlayer *handle = reinterpret_cast<FalconPlayer *>(&viewer);
        const FalconBlockPos position{2, 80, WALL_Z};
        require(arena.mApi.playerSendBlock(handle, position, 0, "oak_log", "{\"pillar_axis\":\"x\"}") == 1
                        && shown.find(2, 80, WALL_Z) != nullptr
                        && shown.find(2, 80, WALL_Z)->mStates.getString("pillar_axis") == "x",
                "the block was not shown in its state");
        require(arena.mApi.playerSendBlock(handle, position, 1, "minecraft:water", nullptr) == 1 && shown.size() == 2,
                "the water was not shown in the block");
        require(arena.mApi.playerResetBlock(handle, position) == 1 && shown.isEmpty(),
                "the real block was not shown again on both layers");

        require(arena.mApi.playerSendBlock(handle, position, 0, "minecraft:not_a_block", nullptr) == 0
                        && arena.mApi.playerSendBlock(handle, position, 2, GLASS, nullptr) == 0
                        && arena.mApi.playerSendBlock(handle, FalconBlockPos{2, 5000, 5}, 0, GLASS, nullptr) == 0
                        && arena.mApi.playerSendBlock(handle, FalconBlockPos{-5, 80, 5}, 0, GLASS, nullptr) == 0,
                "a block that can't be shown was accepted");
        require(shown.isEmpty(), "a refused block was kept");
    }

    void shownBlocksAreBounded() {
        const BlockState *glass = SubChunk::intern(BlockState(GLASS));
        ShownBlocks shown;
        for (int32_t index = 0; index < (int32_t) ShownBlocks::MAX_BLOCKS; ++index)
            require(shown.show(Vector3i(index & 127, 0, index >> 7), 0, glass), "a block under the limit was refused");
        require(!shown.show(Vector3i(0, 1, 0), 0, glass), "the limit was passed");
        require(shown.show(Vector3i(0, 0, 0), 0, glass) && shown.size() == ShownBlocks::MAX_BLOCKS,
                "a block already shown was counted twice");
        shown.forgetColumn(ChunkStreamHandler::packChunk(0, 0));
        require(shown.size() == ShownBlocks::MAX_BLOCKS - 256 && shown.show(Vector3i(0, 1, 0), 0, glass),
                "a forgotten chunk left no room");

        shown.clear();
        shown.show(Vector3i(-1, -64, -17), 0, glass);
        shown.show(Vector3i(-1, -48, -17), 1, glass);
        shown.forgetSubChunk(ChunkStreamHandler::packChunk(-1, -2), -4);
        require(shown.find(-1, -64, -17) == nullptr && shown.find(-1, -48, -17, 1) == glass && shown.size() == 1,
                "a sub chunk sent again did not take its own blocks only");
        require(shown.forget(Vector3i(-1, -48, -17), 1) && shown.isEmpty(), "the last block was not forgotten");
    }
}

int main() {
    // a folder of its own: only one process at a time can open a world
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-shown-blocks-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        shownWallStopsItsViewerOnly();
        shownAirOpensRealWall();
        shownFloorHoldsItsViewer();
        realBlocksReplaceShownOnes();
        shownBlocksInOnePacket();
        pluginsShowBlocksByName();
        shownBlocksAreBounded();
        std::cout << "shown block tests passed" << std::endl;
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

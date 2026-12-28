#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/Actor/HopperBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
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

    class RecordingOrigin : public ServerCommandOrigin {
    public:
        explicit RecordingOrigin(ServerNetworkHandler *handler) : ServerCommandOrigin(handler) {}

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            mLast = key;
            for (const std::string &parameter: parameters)
                mLast += "|" + parameter;
        }

        std::string mLast;
    };

    bool pairedWith(Level &level, const Vector3i &position, const Vector3i &other) {
        ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
        return chest != nullptr && chest->isPaired() && chest->getPairPosition() == other
               && chest->getContainer()->getContainerSize() == 54 && chest->getSpawnCompound().get("pairx") != nullptr;
    }

    // no player places or opens anything: the item still goes from the ground to the furnace
    void hopperOverFurnace() {
        ServerNetworkHandler owner("HopperCommand", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        RecordingOrigin console(&owner);
        require(owner.getCommands().dispatch(console, "setblock 8 64 8 blast_furnace")
                        && owner.getCommands().dispatch(console, "fill 8 65 8 8 65 8 hopper"),
                "the furnace and the hopper were not placed: " + console.mLast);
        ItemActorHandler::dropItem(owner, level, Vector3f(8.5f, 66.0f, 8.5f),
                                   owner.createItemStack("minecraft:raw_iron", 1), Vector3f(0.0f, 0.0f, 0.0f), 0);
        for (int tick = 0; tick < HopperBlockActor::COOLDOWN_TICKS * 3; ++tick)
            level.getBlockActors().tick(owner);

        FurnaceBlockActor *furnace = level.getBlockActors().find<FurnaceBlockActor>(Vector3i(8, 64, 8));
        require(furnace != nullptr && furnace->mKind == FurnaceKind::BlastFurnace,
                "a furnace set by /setblock has no contents of its kind");
        require(!furnace->getContainer()->getContainerItem(FurnaceInventory::SLOT_INPUT).isAir(),
                "a hopper set by /fill did not carry the item over it to the furnace below");
    }

    void run() {
        ServerNetworkHandler owner("ChestPairCommand", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        // a running server owns its levels: without it a placement reaches no block
        level.setOwner(&owner);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        RecordingOrigin console(&owner);
        CommandMap &commands = owner.getCommands();

        require(commands.dispatch(console, "setblock 0 64 0 chest") && commands.dispatch(console, "setblock 1 64 0 chest"),
                "setblock did not place the chests: " + console.mLast);
        require(pairedWith(level, Vector3i(0, 64, 0), Vector3i(1, 64, 0))
                        && pairedWith(level, Vector3i(1, 64, 0), Vector3i(0, 64, 0)),
                "two chests set by /setblock side by side did not pair");

        require(commands.dispatch(console, "fill 0 64 2 1 64 2 trapped_chest") && console.mLast == "commands.fill.success|2",
                "fill did not place the trapped chests: " + console.mLast);
        require(pairedWith(level, Vector3i(0, 64, 2), Vector3i(1, 64, 2))
                        && pairedWith(level, Vector3i(1, 64, 2), Vector3i(0, 64, 2)),
                "two trapped chests set by /fill did not pair");

        // a chest the command sets beside a chest of another kind stays single
        require(commands.dispatch(console, "setblock 0 64 4 chest")
                        && commands.dispatch(console, "setblock 1 64 4 trapped_chest"),
                "setblock did not place the mixed chests: " + console.mLast);
        ChestBlockActor *plain = level.getBlockActors().find<ChestBlockActor>(Vector3i(0, 64, 4));
        ChestBlockActor *trapped = level.getBlockActors().find<ChestBlockActor>(Vector3i(1, 64, 4));
        require(plain != nullptr && trapped != nullptr && !plain->isPaired() && !trapped->isPaired(),
                "a chest paired with a trapped chest");

        // a third chest beside a double chest stays single
        require(commands.dispatch(console, "setblock 2 64 0 chest"), "setblock did not place the third chest");
        ChestBlockActor *third = level.getBlockActors().find<ChestBlockActor>(Vector3i(2, 64, 0));
        require(third != nullptr && !third->isPaired() && pairedWith(level, Vector3i(1, 64, 0), Vector3i(0, 64, 0)),
                "a chest set beside a double chest took one of its halves");

        // any block change reported as a placement pairs it, a player's included
        level.setBlock(Vector3i(0, 64, 6), VanillaBlocks::CHEST().toBlockState(), false);
        level.onBlockPlaced(Vector3i(0, 64, 6), VanillaBlocks::CHEST().toBlockState());
        level.setBlock(Vector3i(1, 64, 6), VanillaBlocks::CHEST().toBlockState(), false);
        level.onBlockPlaced(Vector3i(1, 64, 6), VanillaBlocks::CHEST().toBlockState());
        require(pairedWith(level, Vector3i(1, 64, 6), Vector3i(0, 64, 6)), "a placed chest did not pair");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chest-pair-command-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        hopperOverFurnace();
        std::cout << "chest pair command checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Chest pair command regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

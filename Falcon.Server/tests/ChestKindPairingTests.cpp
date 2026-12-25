#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/CopperChestBlock.h"
#include "World/Level/Block/Systems/CopperSystem.h"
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

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    const char *const COPPER_CHESTS[] = {"minecraft:copper_chest",
                                         "minecraft:exposed_copper_chest",
                                         "minecraft:weathered_copper_chest",
                                         "minecraft:oxidized_copper_chest",
                                         "minecraft:waxed_copper_chest",
                                         "minecraft:waxed_exposed_copper_chest",
                                         "minecraft:waxed_weathered_copper_chest",
                                         "minecraft:waxed_oxidized_copper_chest"};

    ChestBlockActor &placeChest(Level &level, const Vector3i &position, const BlockState &state) {
        level.setBlock(position, state, false);
        return ChestBlock::getOrCreate(level, position);
    }

    // two chests side by side, both facing the default way; the second looks for the first
    bool pairs(Level &level, int32_t z, const BlockState &first, const BlockState &second) {
        const Vector3i left(0, 64, z);
        const Vector3i right(1, 64, z);
        ChestBlockActor &kept = placeChest(level, left, first);
        placeChest(level, right, second);
        ChestBlock::pair(level, right);
        return kept.isPaired();
    }

    void run() {
        ServerNetworkHandler owner("ChestKinds", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        for (const char *name: COPPER_CHESTS) {
            const ChestBlock *chest = VanillaBlocks::getAs<ChestBlock>(name);
            require(dynamic_cast<const CopperChestBlock *>(chest) != nullptr, std::string(name) + " is no copper chest");
            require(chest->getKind() == ChestBlock::Kind::Copper && std::string(chest->getBlockActorId()) == "Chest",
                    std::string(name) + " is not a chest of the copper kind");
        }

        const BlockState plain = VanillaBlocks::CHEST().toBlockState();
        const BlockState trapped = VanillaBlocks::TRAPPED_CHEST().toBlockState();
        const BlockState copper = VanillaBlocks::COPPER_CHEST().toBlockState();
        const BlockState waxedOxidized = VanillaBlocks::WAXED_OXIDIZED_COPPER_CHEST().toBlockState();

        // copper with copper at any stage, waxed or not
        require(pairs(level, 0, copper, waxedOxidized), "a copper chest did not pair with a waxed oxidized one");
        ChestBlockActor *pairedCopper = level.getBlockActors().find<ChestBlockActor>(Vector3i(0, 64, 0));
        require(pairedCopper != nullptr && pairedCopper->getContainer()->getContainerSize() == 54,
                "the double copper chest does not hold 54 slots");

        // the pair holds while a half weathers or is waxed: both stay chests of the copper kind
        CopperSystem::replaceWithPair(owner, level, Vector3i(0, 64, 0), copper, "minecraft:waxed_copper_chest");
        require(level.getBlockActors().find<ChestBlockActor>(Vector3i(0, 64, 0)) == pairedCopper
                        && pairedCopper->isPaired(),
                "waxing a half split the double copper chest");

        require(pairs(level, 2, plain, plain), "two chests did not pair");
        require(pairs(level, 4, trapped, trapped), "two trapped chests did not pair");
        require(!pairs(level, 6, plain, trapped), "a chest paired with a trapped chest");
        require(!pairs(level, 8, plain, copper), "a chest paired with a copper chest");
        require(!pairs(level, 10, copper, plain), "a copper chest paired with a chest");
        require(!pairs(level, 12, trapped, waxedOxidized), "a trapped chest paired with a copper chest");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chest-kinds-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
        std::cout << "chest kind pairing checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Chest kind pairing regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

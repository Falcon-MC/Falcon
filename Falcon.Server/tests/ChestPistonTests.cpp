#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/BlockTickingQueue.h"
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

    // what the game saves and sends for a half whose pair split
    bool toldToUnpair(const Tag &data) {
        return data.get("forceunpair") != nullptr && data.getByte("forceunpair") == 1 && data.get("pairx") == nullptr;
    }

    // a cleared slab of the spawn chunk, stone at y 63, with its block actors loaded for the piston arm
    struct Fixture {
        ServerNetworkHandler mOwner{"ChestPiston", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Fixture() {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            mLevel.setActiveColumns({BlockTickingQueue::column(0, 0)});
            mLevel.getChunk(0, 0);
            mLevel.getBlockActors().loadChunk(0, 0, {}, mOwner.getCodecContext());
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 75; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }
        }

        ChestBlockActor &chest(const Vector3i &at) {
            BlockState state = VanillaBlocks::CHEST().toBlockState();
            state.mStates.putString("minecraft:cardinal_direction", "north");
            mLevel.setBlock(at, state, false);
            return ChestBlock::getOrCreate(mLevel, at);
        }

        void step() {
            PistonSystem::tick(mOwner, mLevel);
            RedstoneSystem::tickCircuit(mOwner, mLevel);
            mLevel.tickBlockUpdates();
            RedstoneSystem::tick(mOwner, mLevel);
        }
    };

    void run(bool protectedLanding) {
        Fixture fixture;
        Level &level = fixture.mLevel;

        // a double chest along x, facing north; a piston north of the east half pushes it south
        const Vector3i kept(2, 64, 4);
        const Vector3i pushed(3, 64, 4);
        const Vector3i landing(3, 64, 5);
        if (protectedLanding)
            level.setSpawnPosition(Vector3i(3, 64, landing.z + 16));
        const Vector3i beside(4, 64, 5);
        ChestBlockActor &stays = fixture.chest(kept);
        fixture.chest(pushed);
        ChestBlock::pair(level, pushed);
        require(stays.isPaired(), "the test chests did not pair");
        // a lone chest where the pushed half lands: the move never pairs it
        ChestBlockActor &neighbour = fixture.chest(beside);
        require(!neighbour.isPaired(), "the lone chest paired before the move");

        // someone has the double chest open from the half that stays
        stays.addViewer();
        require(stays.getViewerCount() == 1, "the viewer did not count");

        const Vector3i piston(3, 64, 3);
        // stored facing_direction 2 is south: the horizontal ones are stored reversed
        BlockState state = VanillaBlocks::fromIdentifier("minecraft:piston")->toBlockState();
        state.mStates.putInt("facing_direction", RedstoneFace::NORTH);
        level.setBlock(piston, state, false);
        level.setBlock(Vector3i(3, 64, 2), VanillaBlocks::fromIdentifier("minecraft:redstone_block")->toBlockState(),
                       false);
        PistonSystem::onRedstoneUpdate(fixture.mOwner, level, piston, level.getBlockState(piston.x, piston.y, piston.z));
        // the circuit takes the new blocks, gives the power, and the piston answers two ticks later
        for (int tick = 0; tick < 10 && level.getBlockActors().find(pushed) != nullptr; ++tick)
            fixture.step();

        if (protectedLanding) {
            require(level.getBlockActors().find(pushed) && !level.getBlockActors().find(landing)
                            && stays.isPaired() && stays.getViewerCount() == 1,
                    "an outside piston detached a chest before checking the protected destination");
            return;
        }

        require(level.getBlockActors().find(pushed) == nullptr, "the piston did not lift the chest");
        require(!stays.isPaired() && stays.getViewerCount() == 0,
                "the half left behind stayed paired or kept its viewer");
        require(toldToUnpair(stays.saveNbt()) && toldToUnpair(stays.getSpawnCompound()),
                "the half left behind does not tell clients its pair split");

        bool landed = false;
        for (int tick = 0; tick < 6 && !landed; ++tick) {
            fixture.step();
            landed = level.getBlockActors().find<ChestBlockActor>(landing) != nullptr;
        }
        require(landed, "the piston did not move the chest");

        ChestBlockActor *moved = level.getBlockActors().find<ChestBlockActor>(landing);
        require(!moved->isPaired() && toldToUnpair(moved->getSpawnCompound()),
                "the moved half landed still paired");
        require(moved->getContainer()->getContainerSize() == 27, "the moved half still opens as a double chest");
        require(!neighbour.isPaired() && !stays.isPaired(), "the moved half paired with a chest beside where it landed");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chest-piston-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(false);
        run(true);
        std::cout << "chest piston checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Chest piston regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

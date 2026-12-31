#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/MovingBlockActor.h"
#include "World/Level/Block/Actor/PistonArmBlockActor.h"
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

    // a moving block holds the place of a pushed block until it lands, and the sand above does not fall into it
    void movingBlocksHoldTheirPlace() {
        Fixture fixture;
        Level &level = fixture.mLevel;
        const Vector3i piston(8, 64, 3), first(8, 64, 4), second(8, 64, 5), last(8, 64, 6), sand(8, 65, 5);
        const auto name = [&](const Vector3i &at) { return level.getBlockState(at.x, at.y, at.z).mName; };

        BlockState state = VanillaBlocks::fromIdentifier("minecraft:piston")->toBlockState();
        state.mStates.putInt("facing_direction", RedstoneFace::NORTH);
        level.setBlock(piston, state, false);
        level.onBlockPlaced(piston, state);
        const auto *arm = level.getBlockActors().find<PistonArmBlockActor>(piston);
        require(arm != nullptr && arm->getProgress() == 0.0f && !arm->isMoving(),
                "a placed piston has no block actor for the client to draw its head from");

        level.setBlock(first, BlockState("minecraft:stone"), false);
        level.setBlock(second, BlockState("minecraft:dirt"), false);
        level.setBlock(sand, BlockState("minecraft:sand"), false);
        level.setBlock(Vector3i(8, 64, 2), VanillaBlocks::fromIdentifier("minecraft:redstone_block")->toBlockState(),
                       false);
        PistonSystem::onRedstoneUpdate(fixture.mOwner, level, piston, state);
        for (int tick = 0; tick < 10 && name(last) != BlockNames::MOVING_BLOCK; ++tick)
            fixture.step();
        require(name(second) == BlockNames::MOVING_BLOCK && name(last) == BlockNames::MOVING_BLOCK,
                "no moving block holds the places of the pushed blocks");
        const auto *moving = level.getBlockActors().find<MovingBlockActor>(last);
        const Tag carried = moving == nullptr ? Tag::ofCompound() : moving->getSpawnCompound();
        require(moving != nullptr && carried.get("movingBlock") != nullptr
                        && carried.get("movingBlock")->getString("name") == "minecraft:dirt"
                        && carried.getInt("pistonPosZ") == piston.z && carried.getByte("expanding") == 1,
                "the moving block does not say what it carries");

        for (int tick = 0; tick < 6 && name(last) == BlockNames::MOVING_BLOCK; ++tick)
            fixture.step();
        require(name(second) == "minecraft:stone" && name(last) == "minecraft:dirt", "the pushed blocks did not land");
        require(name(sand) == "minecraft:sand", "the sand fell into a moving block");
        require(level.getBlockActors().find(last) == nullptr, "the moving block left its block actor behind");
    }
}

namespace {
    // a client that joins later draws the arm from the block actor alone
    void restingPiston() {
        Fixture fixture;
        const Vector3i position(5, 64, 9);
        fixture.mLevel.setBlock(position, VanillaBlocks::fromIdentifier("minecraft:sticky_piston")->toBlockState(),
                                false);
        const BlockActor *arm = fixture.mLevel.getBlockActors().find(position);
        require(arm != nullptr && arm->getSpawnCompound().getString("id") == "PistonArm"
                        && arm->getSpawnCompound().getByte("Sticky") == 1,
                "a piston that never moved has no arm to send");
    }

    // a world saved in the middle of a move goes on with it once loaded, the chest it carries with its content
    void savedMoveGoesOn(bool pistonGone) {
        Fixture fixture;
        Level &level = fixture.mLevel;
        BlockActorStore &store = level.getBlockActors();
        const Vector3i piston(8, 64, 9), pushed(8, 64, 10), landing(8, 64, 11);
        const auto name = [&](const Vector3i &at) { return level.getBlockState(at.x, at.y, at.z).mName; };

        fixture.chest(pushed).setLootTable("kept", 1);
        BlockState state = VanillaBlocks::fromIdentifier("minecraft:piston")->toBlockState();
        state.mStates.putInt("facing_direction", RedstoneFace::NORTH);
        level.setBlock(piston, state, false);
        level.onBlockPlaced(piston, state);
        level.setBlock(Vector3i(8, 64, 8), VanillaBlocks::fromIdentifier("minecraft:redstone_block")->toBlockState(),
                       false);
        PistonSystem::onRedstoneUpdate(fixture.mOwner, level, piston, state);
        for (int tick = 0; tick < 10 && name(landing) != BlockNames::MOVING_BLOCK; ++tick)
            fixture.step();
        require(name(landing) == BlockNames::MOVING_BLOCK, "the piston did not push the chest");

        const std::vector<Tag> saved = store.saveChunk(0, 0);
        PistonSystem::forgetLevel(level);
        store.unloadChunk(0, 0);
        if (pistonGone)
            level.setBlockState(piston.x, piston.y, piston.z, BlockState(BlockNames::AIR));
        store.loadChunk(0, 0, saved, fixture.mOwner.getCodecContext());
        if (pistonGone)
            store.take(piston);
        require(store.find<MovingBlockActor>(landing) != nullptr, "the move was not saved");

        for (int tick = 0; tick < 6 && name(landing) == BlockNames::MOVING_BLOCK; ++tick) {
            store.tick(fixture.mOwner);
            fixture.step();
        }
        require(name(landing) == "minecraft:chest", "the saved move did not end");
        const auto *chest = store.find<ChestBlockActor>(landing);
        require(chest != nullptr && chest->getLootTable() == "kept",
                "the chest lost its data in a saved move");
        if (!pistonGone)
            require(!store.find<PistonArmBlockActor>(piston)->isMoving(), "the loaded piston moves for ever");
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
        movingBlocksHoldTheirPlace();
        savedMoveGoesOn(false);
        savedMoveGoesOn(true);
        restingPiston();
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

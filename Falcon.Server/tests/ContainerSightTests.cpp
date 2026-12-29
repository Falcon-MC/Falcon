#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InteractionSight.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i CHEST(8, 64, 8);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a chest on stone in a cleared area, a player three blocks north of it who looks at it
    struct Fixture {
        ServerNetworkHandler mOwner{"Container sight", "", 1};
        Level &mLevel;
        ServerPlayer *mPlayer = nullptr;
        int mClicks = 0;

        explicit Fixture(DimensionType dimension = DimensionType::Overworld)
                : mLevel(mOwner.getWorlds().getDefault().getLevel(dimension)) {
            mLevel.setOwner(&mOwner);
            // Placement requires a populated chunk even when the clicked block is already visible.
            mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);
            mLevel.getBlockActors().loadChunk(0, 0, {}, mOwner.getCodecContext());
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 75; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }
            BlockState chest = VanillaBlocks::CHEST().toBlockState();
            chest.mStates.putString("minecraft:cardinal_direction", "north");
            mLevel.setBlock(CHEST, chest, false);
            ChestBlock::getOrCreate(mLevel, CHEST);

            const NetworkIdentifier id("sight", 4601);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 4601, &mOwner).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(mLevel);
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->setGameType((int32_t) GameType::Creative);
            // no spawn protection for an operator
            mPlayer->setOp(true);
            mPlayer->setPosition(Vector3f(8.5f, 64.0f, 5.5f));
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
        }

        // rows of blocks between the player and the chest, wider and higher than what the player could look past
        void wall(const char *identifier, int height) {
            for (int x = 1; x < 15; ++x) {
                for (int y = 64; y < 64 + height; ++y)
                    mLevel.setBlockState(x, y, 7, VanillaBlocks::fromIdentifier(identifier)->toBlockState());
            }
        }

        bool click(const Vector3i &position, int face, Vector3f hit) {
            ItemUseTransaction use;
            use.mBlockFace = face;
            use.mBlockPosition = position;
            use.mPlayerPosition = mPlayer->getEyePosition();
            // never the same click twice: the server drops the second one
            hit.x += 0.01f * (float) ++mClicks;
            use.mClickPosition = hit;
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;
            return BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
        }

        bool opens() {
            return click(CHEST, 2, Vector3f(0.5f, 0.3f, 0.0625f));
        }
    };

    void containersStayShutBehindWalls() {
        Fixture fixture;
        require(fixture.opens(), "a chest in plain sight did not open");
        fixture.wall("minecraft:stone", 8);
        require(!fixture.opens(), "a chest opened through a wall");
        // a hole at the player's feet shows the chest
        fixture.mLevel.setBlockState(8, 64, 7, BlockState(BlockNames::AIR));
        require(fixture.opens(), "a chest seen through a hole in the wall did not open");
    }

    // a fence stops a body at a block and a half, not a look over it
    void containersOpenOverAFence() {
        Fixture fixture;
        fixture.wall("minecraft:oak_fence", 1);
        require(fixture.opens(), "a chest behind a fence did not open");
    }

    // a player crawls under a slab: its head is not where a standing one would be, inside the ceiling
    void containersOpenFromUnderACeiling() {
        Fixture fixture;
        for (int x = 7; x <= 9; ++x) {
            for (int z = 4; z <= 7; ++z)
                fixture.mLevel.setBlockState(x, 65, z, VanillaBlocks::STONE().toBlockState());
        }
        require(fixture.opens(), "a container did not open for a player under a low ceiling");
    }

    // a click is answered before the moves that led to it: the server still sees the player behind the corner
    void containersOpenForAPlayerWhoJustMoved() {
        Fixture fixture;
        fixture.wall("minecraft:stone", 8);
        for (int y = 64; y < 72; ++y)
            fixture.mLevel.setBlockState(9, y, 7, BlockState(BlockNames::AIR));
        fixture.mPlayer->setPosition(Vector3f(7.0f, 64.0f, 6.5f));
        const Vector3f face(0.9f, 0.4f, 0.0625f);
        const auto seesFrom = [&](const Vector3f &client) {
            return InteractionSight::seesBlock(fixture.mLevel, *fixture.mPlayer, CHEST,
                                               fixture.mLevel.getBlockState(CHEST.x, CHEST.y, CHEST.z), client, face);
        };
        require(!seesFrom(Vector3f(7.0f, 65.62f, 6.5f)), "the test's corner hides nothing");
        require(seesFrom(Vector3f(9.5f, 65.62f, 6.5f)), "a player who had just passed the corner was refused");
        // a client cannot claim to stand past the wall
        fixture.mLevel.setBlockState(9, 64, 7, VanillaBlocks::STONE().toBlockState());
        fixture.wall("minecraft:stone", 8);
        require(!seesFrom(Vector3f(8.5f, 65.62f, 8.5f)), "a client past the wall by its word opened a container");
    }

    void interactAtHeightLimits(DimensionType dimension, bool upper) {
        Fixture fixture(dimension);
        Level &level = fixture.mLevel;
        ServerPlayer &player = *fixture.mPlayer;
        const int32_t y = upper ? level.getMaxY() : level.getMinY();
        const int32_t outside = y + (upper ? 1 : -1);
        const Vector3i at(8, y, 8);
        const int face = upper ? 1 : 0;
        const Vector3f hit(0.5f, upper ? 0.875f : 0.0f, 0.5f);
        level.setBlockState(at.x, y + 1, at.z, BlockState(BlockNames::AIR));
        level.setBlockState(at.x, outside, at.z, BlockState(BlockNames::AIR));
        level.setBlock(at, VanillaBlocks::CHEST().toBlockState(), false);
        ChestBlock::getOrCreate(level, at);
        player.setPosition(Vector3f(8.5f, (float) y + (upper ? 1.5f : -3.0f), 8.5f));

        require(fixture.click(at, face, hit), "the chest refused a click at the dimension height limit");
        player.getInventoryManager().closeAllWindows();
        player.getInventory().setItemInHand(fixture.mOwner.createItemStack("minecraft:stone", 1));
        require(player.getInventory().getItemInHand().mBlockDefinition != nullptr, "the test needs a placeable item");
        require(fixture.click(at, face, hit), "holding a block prevented opening a chest at the height limit");
        player.getInventoryManager().closeAllWindows();

        level.setBlock(at, VanillaBlocks::STONE().toBlockState(), false);
        require(!fixture.click(at, face, hit) && level.getBlockState(at.x, outside, at.z).mName == BlockNames::AIR,
                "a click placed a block outside the dimension");

        player.getInventory().setItemInHand(fixture.mOwner.createItemStack("minecraft:lava_bucket", 1));
        require(!fixture.click(at, face, hit) && level.getBlockState(at.x, outside, at.z).mName == BlockNames::AIR,
                "a bucket placed liquid outside the dimension");

        player.getInventory().setItemInHand(fixture.mOwner.createItemStack("minecraft:stone", 1));
        level.setBlock(Vector3i(at.x + 1, y, at.z), BlockState(BlockNames::AIR), false);
        require(fixture.click(at, 5, Vector3f(0.9f, 0.5f, 0.5f))
                        && level.getBlockState(at.x + 1, y, at.z).mName == BlockNames::STONE,
                "the placement guard refused a destination at the dimension height limit");

        BlockState slab = VanillaBlocks::OAK_SLAB().toBlockState();
        slab.mStates.putString("minecraft:vertical_half", upper ? "bottom" : "top");
        level.setBlock(at, slab, false);
        player.getInventory().setItemInHand(fixture.mOwner.createItemStack("minecraft:oak_slab", 1));
        require(fixture.click(at, face, hit)
                        && level.getBlockState(at.x, y, at.z).mName == VanillaBlocks::OAK_DOUBLE_SLAB().getIdentifier(),
                "the slab could not merge into the clicked cell at the height limit");

        if (upper && dimension == DimensionType::Overworld) {
            level.setBlock(at, VanillaBlocks::fromIdentifier("minecraft:oak_stairs")->toBlockState(), false);
            player.getInventory().setItemInHand(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));
            require(fixture.click(at, face, hit) && level.getBlockStateAtLayer(at.x, at.y, at.z, 1).mName == BlockNames::WATER,
                    "the bucket could not waterlog the clicked block at the height limit");
        }
    }

    void everyContainerIsCovered() {
        for (const char *name: {"minecraft:chest", "minecraft:barrel", "minecraft:furnace", "minecraft:hopper",
                                "minecraft:ender_chest", "minecraft:undyed_shulker_box", "minecraft:crafting_table",
                                "minecraft:anvil", "minecraft:enchanting_table", "minecraft:smithing_table"})
            require(InteractionSight::isContainer(VanillaBlocks::fromIdentifier(name)->toBlockState()),
                    std::string(name) + " opens through walls");
        require(!InteractionSight::isContainer(VanillaBlocks::STONE().toBlockState()), "stone is no container");
    }

    void vehiclesHideBehindWalls() {
        Fixture fixture;
        fixture.mLevel.setBlockState(CHEST.x, CHEST.y, CHEST.z, BlockState(BlockNames::AIR));
        const ServerActor *minecart = fixture.mOwner.spawnActor(fixture.mLevel, "minecraft:chest_minecart",
                                                                Vector3f(8.5f, 64.0f, 9.5f));
        require(minecart != nullptr, "the chest minecart did not spawn");
        const auto sees = [&] {
            return InteractionSight::seesActor(fixture.mLevel, *fixture.mPlayer, *minecart, Vector3f(), Vector3f());
        };
        require(sees(), "a chest minecart in plain sight was hidden");
        fixture.wall("minecraft:stone", 8);
        require(!sees(), "a chest minecart was seen through a wall");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        containersStayShutBehindWalls();
        containersOpenOverAFence();
        containersOpenFromUnderACeiling();
        containersOpenForAPlayerWhoJustMoved();
        interactAtHeightLimits(DimensionType::Overworld, true);
        interactAtHeightLimits(DimensionType::Overworld, false);
        interactAtHeightLimits(DimensionType::Nether, true);
        everyContainerIsCovered();
        vehiclesHideBehindWalls();
        std::cout << "container sight checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}

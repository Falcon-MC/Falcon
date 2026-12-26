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
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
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
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        ServerPlayer *mPlayer = nullptr;
        int mClicks = 0;

        Fixture() {
            mLevel.setOwner(&mOwner);
            mLevel.getChunk(0, 0);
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

        // whether a click on the front of the chest opens it
        bool opens() {
            ItemUseTransaction use;
            use.mBlockFace = 2;
            use.mBlockPosition = CHEST;
            use.mPlayerPosition = mPlayer->getEyePosition();
            // never the same click twice: the server drops the second one
            use.mClickPosition = Vector3f(0.5f, 0.3f + 0.01f * (float) ++mClicks, 0.0625f);
            return BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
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
        everyContainerIsCovered();
        vehiclesHideBehindWalls();
        std::cout << "container sight checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}

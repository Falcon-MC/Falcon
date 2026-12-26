#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InteractionSight.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/ActorAttributes.h"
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
            use.mPlayerPosition = mPlayer->getPosition();
            // never the same click twice: the server drops the second one
            use.mClickPosition = Vector3f(0.5f, 0.3f + 0.01f * (float) ++mClicks, 0.0625f);
            return BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
        }
    };

    void chestsAreNotOpenedThroughWalls() {
        Fixture fixture;
        require(fixture.opens(), "a chest in plain sight did not open");
        fixture.wall("minecraft:stone", 8);
        require(!fixture.opens(), "a chest opened through a wall");
        // a hole at the player's feet shows the chest
        fixture.mLevel.setBlockState(8, 64, 7, BlockState(BlockNames::AIR));
        require(fixture.opens(), "a chest seen through a hole in the wall did not open");
    }

    // a fence stops a body at a block and a half, not a look over it
    void chestsOpenOverAFence() {
        Fixture fixture;
        fixture.wall("minecraft:oak_fence", 1);
        require(fixture.opens(), "a chest behind a fence did not open");
    }

    void vehiclesHideBehindWalls() {
        Fixture fixture;
        const AxisAlignedBB minecart(8.0f, 64.0f, 9.0f, 9.0f, 64.7f, 10.0f);
        fixture.mLevel.setBlockState(CHEST.x, CHEST.y, CHEST.z, BlockState(BlockNames::AIR));
        require(InteractionSight::seesBox(fixture.mLevel, *fixture.mPlayer, minecart),
                "a chest minecart in plain sight was hidden");
        fixture.wall("minecraft:stone", 8);
        require(!InteractionSight::seesBox(fixture.mLevel, *fixture.mPlayer, minecart),
                "a chest minecart was seen through a wall");
    }
}

int main() {
    try {
        chestsAreNotOpenedThroughWalls();
        chestsOpenOverAFence();
        vehiclesHideBehindWalls();
        std::cout << "container sight checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}

#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PlayerAccess.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/ItemProperties.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i GROUND(8, 63, 6);
    const Vector3i ABOVE(8, 64, 6);
    const int32_t NORTH = 2;
    const int32_t UP = 1;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a stone floor in a cleared area, a survival operator on it: no spawn protection unless a case drops the rank
    struct Fixture {
        ServerNetworkHandler mOwner{"World protection", "", 1};
        Level &mLevel;
        ServerPlayer *mPlayer = nullptr;
        int mClicks = 0;

        // properties close the world and open another: they come before anything is built in it
        static Level &openWorld(ServerNetworkHandler &owner, const std::string &properties) {
            if (!properties.empty()) {
                const std::filesystem::path path = std::filesystem::temp_directory_path() / "falcon-visitor.properties";
                std::ofstream(path) << properties;
                owner.setProperties(PropertiesSettings(path.string()));
                std::filesystem::remove(path);
            }
            return owner.getWorlds().getDefault().getOverworld();
        }

        explicit Fixture(const std::string &properties = std::string()) : mLevel(openWorld(mOwner, properties)) {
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

            const NetworkIdentifier id("protection", 4701);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 4701, &mOwner).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(mLevel);
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->setGameType((int32_t) GameType::Survival);
            mPlayer->setOp(true);
            mPlayer->setPosition(Vector3f(8.5f, 64.0f, 3.5f));
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
        }

        void hold(ItemStack item) {
            mPlayer->getInventory().setItemInHand(std::move(item));
        }

        void click(const Vector3i &position, int32_t face) {
            ItemUseTransaction use;
            use.mBlockFace = face;
            use.mBlockPosition = position;
            use.mItemInHand = mPlayer->getInventory().getItemInHand();
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;
            // never the same click twice: the server drops the second one
            use.mClickPosition = Vector3f(0.5f, 0.3f + 0.01f * (float) ++mClicks, 0.5f);
            BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
        }

        std::string at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z).mName;
        }
    };

    void bucketsFollowTheProtections() {
        Fixture fixture;
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));

        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied in adventure mode");
        fixture.mPlayer->setGameType((int32_t) GameType::Survival);

        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:deny"));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied over a deny block");
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState(BlockNames::AIR));

        // the clicked block is outside the protected spawn, the one in front of it inside
        fixture.mLevel.setSpawnPosition(Vector3i(8, 64, ABOVE.z - 16));
        const Vector3i outside(ABOVE.x, ABOVE.y, ABOVE.z + 1);
        fixture.mLevel.setBlockState(outside.x, outside.y, outside.z, VanillaBlocks::STONE().toBlockState());
        fixture.mPlayer->setOp(false);
        fixture.click(outside, NORTH);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a bucket was emptied into the protected spawn");
        fixture.mPlayer->setOp(true);

        fixture.mLevel.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, BlockState("minecraft:end_portal"));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:end_portal", "a bucket replaced an end portal");
        fixture.mLevel.setBlockState(ABOVE.x, ABOVE.y, ABOVE.z, BlockState(BlockNames::AIR));

        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "a bucket no longer empties where it may");
    }

    void toolsFollowAdventureMode() {
        Fixture fixture;
        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.mLevel.setBlockState(GROUND.x, GROUND.y, GROUND.z, BlockState(BlockNames::GRASS_BLOCK));

        ItemStack hoe = fixture.mOwner.createItemStack("minecraft:iron_hoe", 1);
        fixture.hold(hoe);
        fixture.click(GROUND, UP);
        require(fixture.at(GROUND) == BlockNames::GRASS_BLOCK, "a hoe tilled in adventure mode");

        hoe.mCanPlace.push_back(BlockNames::GRASS_BLOCK);
        fixture.hold(hoe);
        fixture.click(GROUND, UP);
        require(fixture.at(GROUND) == "minecraft:farmland", "a hoe did not till a block its can_place_on names");

        fixture.mLevel.setBlockState(GROUND.x, GROUND.y, GROUND.z, BlockState("minecraft:obsidian"));
        fixture.hold(fixture.mOwner.createItemStack("minecraft:end_crystal", 1));
        fixture.click(GROUND, UP);
        require(fixture.mPlayer->getInventory().getItemInHand().isAir(),
                "an end crystal was refused in adventure mode");
    }

    void allowAndDenyBlocksDecide() {
        Fixture fixture;
        // out of the protected spawn
        fixture.mLevel.setSpawnPosition(Vector3i(500, 64, 500));
        const auto mayMine = [&] {
            return BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND);
        };

        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:deny"));
        fixture.mPlayer->setGameType((int32_t) GameType::Creative);
        fixture.mPlayer->setOp(false);
        require(!mayMine(), "creative alone got past a deny block");
        fixture.mPlayer->setOp(true);
        require(mayMine(), "an operator in creative was stopped by a deny block");
        fixture.mPlayer->setGameType((int32_t) GameType::Survival);
        require(!mayMine(), "an operator in survival got past a deny block");

        fixture.mPlayer->setGameType((int32_t) GameType::Adventure);
        fixture.mPlayer->setOp(false);
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState(BlockNames::AIR));
        require(!mayMine(), "adventure mode mined a block no item names");
        fixture.mLevel.setBlockState(GROUND.x, 61, GROUND.z, BlockState("minecraft:allow"));
        require(mayMine(), "an allow block did not let adventure mode mine");
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "an allow block did not let adventure mode build");
    }

    void lockedItemsStayInTheirSlot() {
        Fixture fixture;
        ItemStack shield = fixture.mOwner.createItemStack("minecraft:shield", 1);
        ItemProperties::setLockMode(shield.mTag, ItemLockMode::LockInSlot);
        fixture.hold(shield);
        InventoryHandler::swapOffhand(fixture.mOwner, *fixture.mPlayer);
        require(fixture.mPlayer->getInventory().getOffhand().isAir(), "a locked shield went to the off hand");

        ItemProperties::setLockMode(shield.mTag, ItemLockMode::None);
        fixture.hold(shield);
        InventoryHandler::swapOffhand(fixture.mOwner, *fixture.mPlayer);
        require(!fixture.mPlayer->getInventory().getOffhand().isAir(), "a free shield did not go to the off hand");
    }

    void visitorsOnlyLook() {
        Fixture fixture("default-player-permission-level=visitor\nspawn-protection=0\n");
        fixture.mLevel.setSpawnPosition(Vector3i(500, 64, 500));
        fixture.hold(fixture.mOwner.createItemStack("minecraft:water_bucket", 1));

        fixture.mPlayer->setOp(false);
        require(PlayerAccess::isVisitor(fixture.mOwner, *fixture.mPlayer), "a player without a rank is no visitor");
        require(!BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND), "a visitor may mine");
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == BlockNames::AIR, "a visitor changed the world: " + fixture.at(ABOVE));

        fixture.mPlayer->setOp(true);
        require(BlockActionHandler::canBreakBlock(fixture.mOwner, *fixture.mPlayer, GROUND),
                "an operator may not mine");
        fixture.click(GROUND, UP);
        require(fixture.at(ABOVE) == "minecraft:water", "an operator was held to the rank of the visitors");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        bucketsFollowTheProtections();
        toolsFollowAdventureMode();
        allowAndDenyBlocksDecide();
        lockedItemsStayInTheirSlot();
        visitorsOnlyLook();
        std::cout << "world protection checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}

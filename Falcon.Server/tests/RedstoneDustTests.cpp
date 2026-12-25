#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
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
    const int32_t FLOOR = 99;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState block(const char *identifier) {
        const Block *value = VanillaBlocks::fromIdentifier(identifier);
        require(value != nullptr, std::string("no block ") + identifier);
        return value->toBlockState();
    }

    BlockState facing(const char *identifier, const char *property, const char *direction) {
        BlockState state = block(identifier);
        state.mStates.putString(property, direction);
        return state;
    }

    // a stone floor in empty chunks, away from the generated spawn chunk
    struct Arena {
        ServerNetworkHandler mOwner{"Dust", "", 1};
        Level *mLevel = nullptr;
        ServerPlayer *mPlayer = nullptr;

        Arena() {
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            mLevel->setOwner(&mOwner);
            for (int32_t x = 1; x <= 3; x++) {
                for (int32_t z = -1; z <= 1; z++) {
                    mLevel->dropChunk(x, z);
                    mLevel->insertChunk(LevelChunk(x, z)).setPopulated(true);
                    mLevel->getBlockActors().loadChunk(x, z, {}, mOwner.getCodecContext());
                }
            }
            for (int32_t x = 28; x <= 38; x++)
                for (int32_t z = 0; z <= 10; z++)
                    mLevel->setBlock(Vector3i(x, FLOOR, z), block("minecraft:stone"), false);

            const NetworkIdentifier id("dust", 9031);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 9031).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(Vector3f(30.5f, (float) FLOOR + 1.0f, 4.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setGameType((int32_t) GameType::Survival);
            // past the spawn protection
            player.setOp(true);
            player.getInventoryManager().attach(&player, &mOwner);
            player.getInventory().setSelectedSlot(0);
            mPlayer = &player;
        }

        BlockState at(const Vector3i &position) {
            return mLevel->getBlockState(position.x, position.y, position.z);
        }

        // a player puts dust on top of the block under `position`
        void placeDust(const Vector3i &position) {
            ItemStack dust = mOwner.createItemStack("minecraft:redstone", 1);
            dust.mBlockDefinition = mOwner.getBlockDefinitions().getDefinition("minecraft:redstone_wire");
            mPlayer->getInventory().setItemInHand(dust);

            ItemUseTransaction use;
            use.mBlockFace = RedstoneFace::UP;
            use.mHotbarSlot = mPlayer->getInventory().getSelectedSlot();
            use.mItemInHand = mPlayer->getInventory().getItemInHand();
            use.mBlockPosition = Vector3i(position.x, position.y - 1, position.z);
            use.mPlayerPosition = mPlayer->getPosition();
            use.mClickPosition = Vector3f(0.5f, 1.0f, 0.5f);
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;
            BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
            require(at(position).mName == "minecraft:redstone_wire", "the dust was not placed");
        }

        void expectShape(const Vector3i &position, const std::string &north, const std::string &south,
                         const std::string &west, const std::string &east, const std::string &name) {
            const Tag states = at(position).mStates;
            const std::string shape = states.getString("redstone_north") + " " + states.getString("redstone_south")
                                      + " " + states.getString("redstone_west") + " "
                                      + states.getString("redstone_east");
            require(shape == north + " " + south + " " + west + " " + east, name + " has the shape " + shape);
        }

        bool connects(const BlockState &state, int side) {
            const Vector3i position(36, FLOOR + 1, 8);
            mLevel->setBlock(position, state, false);
            return RedstoneSystem::canConnectWireTo(*mLevel, position, side);
        }
    };

    // the last dust placed used to keep its four arms
    void squareOfDust(Arena &arena) {
        const Vector3i northWest(32, FLOOR + 1, 2), northEast(33, FLOOR + 1, 2), southEast(33, FLOOR + 1, 3),
                southWest(32, FLOOR + 1, 3);
        arena.placeDust(northWest);
        arena.expectShape(northWest, "side", "side", "side", "side", "a lone dust");
        arena.placeDust(northEast);
        arena.expectShape(northWest, "none", "none", "side", "side", "the west end of a line");
        arena.expectShape(northEast, "none", "none", "side", "side", "the east end of a line");
        arena.placeDust(southEast);
        arena.placeDust(southWest);
        arena.expectShape(northWest, "none", "side", "none", "side", "the north west corner");
        arena.expectShape(northEast, "none", "side", "side", "none", "the north east corner");
        arena.expectShape(southEast, "side", "none", "side", "none", "the south east corner");
        arena.expectShape(southWest, "side", "none", "none", "side", "the south west corner");
    }

    void dustOverAnEdge(Arena &arena) {
        const Vector3i lower(32, FLOOR + 1, 6), upper(33, FLOOR + 2, 6);
        arena.mLevel->setBlock(Vector3i(33, FLOOR + 1, 6), block("minecraft:stone"), false);
        arena.placeDust(lower);
        arena.placeDust(upper);
        arena.expectShape(lower, "none", "none", "side", "up", "the dust under the edge");
        arena.expectShape(upper, "none", "none", "side", "side", "the dust over the edge");

        BlockActionHandler::destroyBlock(arena.mOwner, *arena.mLevel, upper, arena.at(upper), false, ItemStack::air());
        arena.expectShape(lower, "side", "side", "side", "side", "the dust left under the edge");
    }

    void connections(Arena &arena) {
        const char *const cardinal = "minecraft:cardinal_direction";
        for (int side = RedstoneFace::NORTH; side <= RedstoneFace::EAST; ++side) {
            const bool alongNorth = side == RedstoneFace::NORTH || side == RedstoneFace::SOUTH;
            require(arena.connects(facing("minecraft:unpowered_comparator", cardinal, "north"), side),
                    "dust ignores a side of a comparator");
            require(arena.connects(facing("minecraft:unpowered_repeater", cardinal, "north"), side) == alongNorth,
                    "dust joins the wrong sides of a repeater");
            require(arena.connects(facing("minecraft:observer", "minecraft:facing_direction", "east"), side)
                            == (side == RedstoneFace::EAST),
                    "dust joins an observer elsewhere than at its output");
            require(arena.connects(block("minecraft:unlit_redstone_torch"), side), "dust ignores an unlit torch");
            require(arena.connects(block("minecraft:bell"), side), "dust ignores a bell");
            require(!arena.connects(block("minecraft:stone"), side), "dust joins stone");

            // the head points east, stored reversed: only the dust it points to stays apart
            BlockState piston = block("minecraft:piston");
            piston.mStates.putInt("facing_direction", RedstoneFace::WEST);
            require(arena.connects(piston, side) == (side != RedstoneFace::WEST), "dust joins the head of a piston");
        }
        require(!arena.connects(block("minecraft:unpowered_comparator"), RedstoneFace::NONE),
                "dust climbs to something else than dust");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-dust-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        Arena arena;
        squareOfDust(arena);
        dustOverAnEdge(arena);
        connections(arena);
    } catch (const std::exception &error) {
        std::cout << "Redstone dust regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

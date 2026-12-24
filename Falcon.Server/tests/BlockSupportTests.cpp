#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    using namespace PlacementOrientation;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the spawn chunk keeps its generated terrain: the cases stay in the empty chunks east of it
    struct Arena {
        ServerNetworkHandler mOwner{"Support", "", 1};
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
            const NetworkIdentifier id("support", 9012);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 9012).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(Vector3f(30.5f, 100.0f, 8.5f));
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.setGameType((int32_t) GameType::Survival);
            // past the spawn protection
            player.setOp(true);
            player.getInventoryManager().attach(&player, &mOwner);
            player.getInventory().setSelectedSlot(0);
            mPlayer = &player;
        }

        BlockState block(const char *identifier) {
            const Block *value = VanillaBlocks::fromIdentifier(identifier);
            require(value != nullptr, std::string("no block ") + identifier);
            return value->toBlockState();
        }

        BlockState at(const Vector3i &position) {
            return mLevel->getBlockState(position.x, position.y, position.z);
        }

        void set(const Vector3i &position, const BlockState &state) {
            mLevel->setBlock(position, state, false);
        }

        void take(const Vector3i &position) {
            mLevel->setBlock(position, block("minecraft:air"), true);
        }

        // the item in hand used on a face of a block
        bool click(const Vector3i &position, int32_t face) {
            ItemUseTransaction use;
            use.mBlockFace = face;
            use.mHotbarSlot = mPlayer->getInventory().getSelectedSlot();
            use.mItemInHand = mPlayer->getInventory().getItemInHand();
            use.mBlockPosition = position;
            use.mPlayerPosition = mPlayer->getPosition();
            use.mClickPosition = Vector3f(0.5f, 0.5f, 0.5f);
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;
            return BlockActionHandler::placeBlock(mOwner, *mPlayer, use);
        }
    };

    // the block goes with the one on the side it is held from, and with no other
    void attached(Arena &arena) {
        struct Case {
            const char *mName;
            const char *mState;
            const char *mText;
            int32_t mValue;
            int mSide;
        };
        const Case cases[] = {{"minecraft:lantern", "hanging", nullptr, 0, FACE_DOWN},
                              {"minecraft:lantern", "hanging", nullptr, 1, FACE_UP},
                              {"minecraft:standing_sign", nullptr, nullptr, 0, FACE_DOWN},
                              {"minecraft:standing_banner", nullptr, nullptr, 0, FACE_DOWN},
                              {"minecraft:wall_sign", "facing_direction", nullptr, FACE_SOUTH, FACE_NORTH},
                              {"minecraft:wall_banner", "facing_direction", nullptr, FACE_EAST, FACE_WEST},
                              {"minecraft:oak_hanging_sign", "hanging", nullptr, 1, FACE_UP},
                              {"minecraft:amethyst_cluster", "minecraft:block_face", "west", 0, FACE_EAST},
                              {"minecraft:tube_coral", nullptr, nullptr, 0, FACE_DOWN},
                              {"minecraft:dead_tube_coral", nullptr, nullptr, 0, FACE_DOWN},
                              {"minecraft:tube_coral_fan", nullptr, nullptr, 0, FACE_DOWN},
                              {"minecraft:dead_tube_coral_wall_fan", "coral_direction", nullptr, 0, FACE_EAST},
                              {"minecraft:tube_coral_wall_fan", "coral_direction", nullptr, 3, FACE_NORTH}};

        const Vector3i position(20, 100, 0);
        const BlockState stone = arena.block("minecraft:stone");
        for (const Case &entry: cases) {
            BlockState state = arena.block(entry.mName);
            const std::string key = entry.mState == nullptr ? "" : entry.mState;
            if (entry.mText != nullptr)
                state.mStates.putString(key, entry.mText);
            else if (key == "hanging")
                state.mStates.putByte(key, (int8_t) entry.mValue);
            else if (!key.empty())
                state.mStates.putInt(key, entry.mValue);

            for (int side = FACE_DOWN; side <= FACE_EAST; ++side)
                arena.set(relativePosition(position, side), stone);
            arena.set(position, state);
            for (int side = FACE_DOWN; side <= FACE_EAST; ++side) {
                if (side != entry.mSide)
                    arena.take(relativePosition(position, side));
            }
            require(arena.at(position).mName == entry.mName, std::string(entry.mName) + " fell with its support there");
            arena.take(relativePosition(position, entry.mSide));
            require(arena.at(position).mName == "minecraft:air", std::string(entry.mName) + " stayed in the air");
        }
    }

    // candles and a hanging sign on its bracket need nothing in the game
    void heldByNothing(Arena &arena) {
        const Vector3i position(24, 100, 0);
        const Vector3i below(24, 99, 0);
        for (const char *name: {"minecraft:candle", "minecraft:oak_hanging_sign"}) {
            arena.set(below, arena.block("minecraft:stone"));
            arena.set(position, arena.block(name));
            arena.take(below);
            require(arena.at(position).mName == name, std::string(name) + " fell");
        }
        arena.take(position);
    }

    // against a wall the item gives the block that holds on to that wall
    void placedOnWalls(Arena &arena) {
        Vector3i wall(28, 100, 0);
        Vector3i placed(28, 100, 1);
        const auto place = [&](const char *item) {
            // the same click twice in a row counts once
            wall.x += 2;
            placed.x += 2;
            arena.set(wall, arena.block("minecraft:stone"));
            arena.mPlayer->getInventory().setItemInHand(arena.mOwner.createItemStack(item, 1));
            require(arena.click(wall, FACE_SOUTH), std::string(item) + " was not placed on the wall");
            return arena.at(placed);
        };

        const BlockState banner = place("minecraft:banner");
        require(banner.mName == "minecraft:wall_banner" && banner.mStates.getInt("facing_direction", -1) == FACE_SOUTH,
                "a banner on a wall is " + banner.mName);
        const BlockState fan = place("minecraft:dead_tube_coral_fan");
        require(fan.mName == "minecraft:dead_tube_coral_wall_fan" && fan.mStates.getInt("coral_direction", -1) == 3,
                "a coral fan on a wall is " + fan.mName);
        const BlockState sign = place("minecraft:oak_hanging_sign");
        const int32_t front = sign.mStates.getInt("facing_direction", -1);
        require(sign.mStates.getByte("hanging", 1) == 0 && (front == FACE_WEST || front == FACE_EAST),
                "a hanging sign on a wall does not hang across it");
        arena.take(wall);
        require(arena.at(placed).mName == "minecraft:oak_hanging_sign", "a hanging sign fell from its bracket");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-support-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        Arena arena;
        attached(arena);
        heldByNothing(arena);
        placedOnWalls(arena);
    } catch (const std::exception &error) {
        std::cout << "Block support regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

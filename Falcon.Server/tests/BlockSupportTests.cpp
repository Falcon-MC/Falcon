#include "Core/Event/EventBus.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Components/BlockPlacementComponent.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/BlockTickingQueue.h"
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
            mLevel->setActiveColumns({BlockTickingQueue::column(1, 0), BlockTickingQueue::column(2, 0),
                                      BlockTickingQueue::column(3, 0)});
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

        void tick(int32_t ticks) {
            for (int32_t tick = 0; tick < ticks; ++tick)
                mLevel->tickBlockUpdates();
        }

        int32_t dropped(const char *identifier) {
            int32_t count = 0;
            for (const auto &item: mOwner.getItemEntities()) {
                const ItemStack &stack = item->getItem();
                if (!stack.isAir() && stack.mDefinition != nullptr && stack.mDefinition->getIdentifier() == identifier)
                    count += stack.mCount;
            }
            return count;
        }

        // the item in hand used on a face of a block, from within reach
        bool click(const Vector3i &position, int32_t face, float across = 0.5f) {
            mPlayer->setPosition(Vector3f((float) position.x + 0.5f, 100.0f, (float) position.z + 4.5f));
            ItemUseTransaction use;
            use.mBlockFace = face;
            use.mHotbarSlot = mPlayer->getInventory().getSelectedSlot();
            use.mItemInHand = mPlayer->getInventory().getItemInHand();
            use.mBlockPosition = position;
            use.mPlayerPosition = mPlayer->getPosition();
            use.mClickPosition = Vector3f(across, 0.5f, 0.5f);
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

    // small plants go with their soil
    void plants(Arena &arena) {
        struct Case {
            const char *mName;
            const char *mSoil;
        };
        const Case cases[] = {{"minecraft:poplar_sapling", "minecraft:grass_block"},
                              {"minecraft:bush", "minecraft:dirt"},
                              {"minecraft:firefly_bush", "minecraft:mud"},
                              {"minecraft:sweet_berry_bush", "minecraft:podzol"},
                              {"minecraft:short_dry_grass", "minecraft:red_sand"},
                              {"minecraft:tall_dry_grass", "minecraft:orange_terracotta"},
                              {"minecraft:crimson_fungus", "minecraft:crimson_nylium"},
                              {"minecraft:warped_roots", "minecraft:soul_soil"},
                              {"minecraft:nether_sprouts", "minecraft:warped_nylium"},
                              {"minecraft:azalea", "minecraft:clay"},
                              {"minecraft:mangrove_propagule", "minecraft:clay"},
                              {"minecraft:leaf_litter", "minecraft:stone"},
                              {"minecraft:sea_pickle", "minecraft:stone"}};
        const Vector3i soil(20, 99, 4);
        const Vector3i plant(20, 100, 4);
        const Vector3i beside(21, 100, 4);
        for (const Case &entry: cases) {
            arena.set(soil, arena.block(entry.mSoil));
            arena.set(plant, arena.block(entry.mName));
            arena.set(beside, arena.block("minecraft:stone"));
            arena.take(beside);
            require(arena.at(plant).mName == entry.mName, std::string(entry.mName) + " fell from its own soil");
            arena.take(soil);
            require(arena.at(plant).mName == "minecraft:air", std::string(entry.mName) + " stayed without its soil");
        }

        const Vector3i log(24, 100, 5);
        const Vector3i cocoa(24, 100, 4);
        BlockState pod = arena.block("minecraft:cocoa");
        pod.mStates.putInt("direction", 0);
        arena.set(log, arena.block("minecraft:jungle_log"));
        arena.set(cocoa, pod);
        arena.take(Vector3i(24, 99, 4));
        require(arena.at(cocoa).mName == "minecraft:cocoa", "a cocoa pod fell from its log");
        arena.take(log);
        require(arena.at(cocoa).mName == "minecraft:air", "a cocoa pod stayed without its log");

        BlockState ripening = arena.block("minecraft:mangrove_propagule");
        ripening.mStates.putByte("hanging", 1);
        const Vector3i leaves(28, 101, 4);
        const Vector3i propagule(28, 100, 4);
        arena.set(leaves, arena.block("minecraft:mangrove_leaves"));
        arena.set(propagule, ripening);
        arena.take(Vector3i(28, 99, 4));
        require(arena.at(propagule).mName == ripening.mName, "a hanging propagule fell from its leaves");
        arena.take(leaves);
        require(arena.at(propagule).mName == "minecraft:air", "a hanging propagule stayed without its leaves");
    }

    // the foot of a plant brings all of it down, a block a tick
    void columns(Arena &arena) {
        struct Case {
            const char *mName;
            const char *mFoot;
            int32_t mStep;
        };
        const Case cases[] = {{"minecraft:bamboo", "minecraft:sand", 1},
                              {"minecraft:kelp", "minecraft:gravel", 1},
                              {"minecraft:twisting_vines", "minecraft:warped_nylium", 1},
                              {"minecraft:chorus_plant", "minecraft:end_stone", 1},
                              {"minecraft:weeping_vines", "minecraft:netherrack", -1},
                              {"minecraft:cave_vines_body_with_berries", "minecraft:stone", -1}};
        const int32_t length = 5;
        int32_t x = 34;
        for (const Case &entry: cases) {
            const Vector3i foot(x += 2, 100, 4);
            const auto part = [&](int32_t index) { return Vector3i(foot.x, foot.y + entry.mStep * index, foot.z); };
            const bool kelp = entry.mName == std::string("minecraft:kelp");
            arena.set(foot, arena.block(entry.mFoot));
            for (int32_t index = 1; index <= length; ++index) {
                arena.set(part(index), arena.block(entry.mName));
                if (kelp)
                    arena.mLevel->setBlockStateAtLayer(foot.x, part(index).y, foot.z, 1,
                                                       arena.block("minecraft:water"));
            }
            arena.mLevel->updateAround(part(length + 1));
            arena.tick(2);
            require(arena.at(part(length)).mName == entry.mName, std::string(entry.mName) + " fell from its own foot");

            arena.take(foot);
            arena.tick(1);
            require(arena.at(part(1)).mName != entry.mName && arena.at(part(length)).mName == entry.mName,
                    std::string(entry.mName) + " does not fall a block a tick");
            arena.tick(length);
            for (int32_t index = 1; index <= length; ++index)
                require(arena.at(part(index)).mName != entry.mName,
                        std::string(entry.mName) + " stayed in the air at " + std::to_string(index));
        }
        require(arena.dropped("minecraft:bamboo") == length && arena.dropped("minecraft:kelp") == length
                        && arena.dropped("minecraft:glow_berries") == length,
                "a fallen plant did not drop each of its blocks");

        const Vector3i stone(50, 100, 4);
        const Vector3i flower(50, 101, 4);
        arena.set(stone, arena.block("minecraft:end_stone"));
        arena.set(flower, arena.block("minecraft:chorus_flower"));
        arena.take(stone);
        arena.tick(1);
        require(arena.at(flower).mName == "minecraft:air" && arena.dropped("minecraft:chorus_flower") == 0,
                "a chorus flower without support stayed or dropped");
    }

    // four of them fit in one block, and all come back when it breaks; turtle eggs go one by one
    void stacks(Arena &arena) {
        const char *const items[] = {"minecraft:candle", "minecraft:sea_pickle", "minecraft:pink_petals",
                                     "minecraft:wildflowers", "minecraft:leaf_litter", "minecraft:turtle_egg"};
        int32_t x = 20;
        for (const char *item: items) {
            const Vector3i floor(x += 2, 99, -4);
            const Vector3i placed(x, 100, -4);
            arena.set(floor, arena.block("minecraft:grass_block"));
            arena.mPlayer->getInventory().setItemInHand(arena.mOwner.createItemStack(item, 5));
            require(arena.click(floor, FACE_UP), std::string(item) + " was not placed");
            // the same click twice in a row counts once
            for (int32_t more = 1; more <= 3; ++more)
                require(arena.click(placed, FACE_UP, 0.1f * (float) more), std::string(item) + " did not add up");
            require(!arena.click(placed, FACE_UP, 0.4f), std::string(item) + " went past four");
            require(arena.at(placed).mName == item
                            && arena.at(Vector3i(x, 101, -4)).mName == "minecraft:air",
                    std::string(item) + " did not stay in its block");
            require(arena.mPlayer->getInventory().getItemInHand().mCount == 1,
                    std::string(item) + " did not use an item for each");

            arena.mPlayer->getInventory().setItemInHand(ItemStack::air());
            const int32_t before = arena.dropped(item);
            BlockActionHandler::breakBlock(arena.mOwner, *arena.mPlayer, placed);
            if (item != std::string("minecraft:turtle_egg")) {
                require(arena.at(placed).mName == "minecraft:air" && arena.dropped(item) == before + 4,
                        std::string(item) + " did not give its four back");
                continue;
            }
            require(arena.at(placed).mStates.getString("turtle_egg_count", "") == "three_egg",
                    "a player took more than one turtle egg");
        }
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

    void heldPlacement(Arena &arena) {
        ServerPlayer &player = *arena.mPlayer;
        auto &inventory = player.getInventory();
        player.setPosition(Vector3f(36.5f, 100.0f, 4.5f));
        player.setRotation(Vector3f(0, 0, 0));
        inventory.setItemInHand(arena.mOwner.createItemStack("minecraft:oak_planks", 4));
        arena.set(Vector3i(36, 99, 8), arena.block("minecraft:stone"));

        InventoryTransactionPacket packet;
        packet.mTransactionType = InventoryTransactionType::ItemUse;
        packet.mBlockFace = FACE_UP;
        packet.mHotbarSlot = inventory.getSelectedSlot();
        packet.mPlayerPosition = player.getEyePosition();
        packet.mClickPosition = Vector3f(0.5f, 1.0f, 0.5f);
        auto send = [&](int32_t y, ItemUseTriggerType trigger, ItemUsePredictedResult prediction) {
            packet.mBlockPosition = Vector3i(36, y, 8);
            packet.mItemInHand = inventory.getItemInHand();
            packet.mTriggerType = trigger;
            packet.mClientInteractPrediction = prediction;
            packet.handle(player.getNetworkIdentifier(), arena.mOwner);
        };

        send(99, ItemUseTriggerType::PlayerInput, ItemUsePredictedResult::Success);
        require(arena.at(Vector3i(36, 100, 8)).mName == "minecraft:oak_planks", "the first press did not build");
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Failure);
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Failure);
        require(arena.at(Vector3i(36, 101, 8)).mName == "minecraft:air" && inventory.getItemInHand().mCount == 3,
                "a failed repeat placed or consumed a block");
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Success);
        require(arena.at(Vector3i(36, 101, 8)).mName == "minecraft:oak_planks", "a successful retry was dropped");
        auto &interact = arena.mOwner.getEventBus().before().mPlayerInteractBlock;
        int repeated = 0;
        const auto id = interact.subscribe([&](PlayerInteractBlockBeforeEvent &) { ++repeated; });
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Success);
        interact.unsubscribe(id);
        require(repeated == 0, "a duplicate success fired a second interaction");
        send(101, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Success);
        require(arena.at(Vector3i(36, 102, 8)).mName == "minecraft:oak_planks" && inventory.getItemInHand().mCount == 1,
                "the held line lost its next support or consumed a duplicate");

        arena.set(Vector3i(36, 99, 8), arena.block("minecraft:dirt"));
        arena.set(Vector3i(36, 100, 8), BlockState("minecraft:short_grass"));
        arena.set(Vector3i(36, 101, 8), arena.block("minecraft:air"));
        arena.set(Vector3i(36, 102, 8), arena.block("minecraft:air"));
        inventory.setItemInHand(arena.mOwner.createItemStack("minecraft:oak_planks", 4));
        send(100, ItemUseTriggerType::PlayerInput, ItemUsePredictedResult::Success);
        require(arena.at(Vector3i(36, 100, 8)).mName == "minecraft:oak_planks", "grass was not replaced");
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Failure);
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Success);
        send(100, ItemUseTriggerType::SimulationTick, ItemUsePredictedResult::Success);
        require(arena.at(Vector3i(36, 101, 8)).mName == "minecraft:oak_planks" && inventory.getItemInHand().mCount == 2,
                "holding on the replaced grass lost or duplicated the next placement");
    }

    // a block put on either half of tall seagrass takes its place, and the other half goes with it
    void placedInSeagrass(Arena &arena) {
        int32_t x = 42;
        for (const int32_t clicked: {100, 101}) {
            x += 2;
            const Vector3i lower(x, 100, 8);
            const Vector3i upper(x, 101, 8);
            arena.set(Vector3i(x, 99, 8), arena.block("minecraft:dirt"));
            for (const Vector3i &half: {lower, upper}) {
                BlockState grass = arena.block("minecraft:seagrass");
                grass.mStates.putString("sea_grass_type", half.y == 100 ? "double_bot" : "double_top");
                arena.mLevel->setBlockState(half.x, half.y, half.z, grass);
                arena.mLevel->setBlockStateAtLayer(half.x, half.y, half.z, 1, WaterBlock::source());
            }
            const Vector3i target(x, clicked, 8);
            arena.mPlayer->getInventory().setItemInHand(arena.mOwner.createItemStack("minecraft:stone", 1));
            require(arena.click(target, FACE_UP), "a block was not placed in seagrass");
            arena.tick(3);
            require(arena.at(target).mName == "minecraft:stone", "a block went next to the seagrass clicked");
            require(arena.at(clicked == 100 ? upper : lower).mName != "minecraft:seagrass",
                    "the other half of the seagrass stayed");
        }
    }
}

namespace {
    // six steps from the log by a path the search also crosses the long way round
    void floweringLeaves(Arena &arena) {
        const Vector3i log(45, 70, 5);
        const Vector3i middle(46, 70, 5);
        const Vector3i end(47, 70, 5);
        BlockState flowered = arena.block("minecraft:azalea_leaves_flowered");
        BlockState plain = arena.block("minecraft:azalea_leaves");
        plain.mStates.putByte("update_bit", 1);
        arena.set(log, arena.block("minecraft:oak_log"));
        arena.set(middle, flowered);
        arena.set(end, plain);
        const Block *ordinary = VanillaBlocks::fromIdentifier(plain.mName);
        ordinary->onRandomTick(arena.mOwner, *arena.mLevel, end, arena.at(end));
        require(arena.at(end).mName == plain.mName, "flowering leaves did not pass on log support");

        const Block *block = VanillaBlocks::fromIdentifier(flowered.mName);
        require(block->hasRandomTick(), "flowering leaves were skipped by random ticks");
        arena.take(log);
        block->onRandomTick(arena.mOwner, *arena.mLevel, middle, arena.at(middle));
        require(arena.at(middle).mName == "minecraft:air", "unsupported flowering leaves stayed");

        for (const char *name: {"minecraft:oak_leaves", "minecraft:azalea_leaves_flowered", "minecraft:mangrove_leaves"}) {
            const BlockState placed = BlockPlacementComponent::apply(arena.block(name), arena.mLevel, 0, 0, FACE_UP,
                                                                      Vector3f(), Vector3f(), middle);
            arena.set(middle, placed);
            block = VanillaBlocks::fromIdentifier(name);
            block->onNeighbourChanged(arena.mOwner, *arena.mLevel, middle, placed);
            block->onRandomTick(arena.mOwner, *arena.mLevel, middle, arena.at(middle));
            require(arena.at(middle).mName == name && arena.at(middle).mStates.getByte("persistent_bit") == 1,
                    "player-placed leaves decayed");
        }
    }

    // a piston holds what stands on it, whichever way it faces and with its arm out too
    void railsStandOnPistons(Arena &arena) {
        const Vector3i piston(37, 70, 9), above(37, 71, 9);
        const Block *rail = VanillaBlocks::fromIdentifier("minecraft:rail");
        for (const char *name: {"minecraft:piston", "minecraft:sticky_piston"}) {
            for (int facing = 0; facing < 6; ++facing) {
                BlockState state = arena.block(name);
                state.mStates.putInt("facing_direction", facing);
                arena.set(piston, state);
                require(rail->canPlaceAt(*arena.mLevel, above, FACE_UP), std::string("no rail stands on a ") + name);
            }
        }
        arena.take(piston);
        require(!rail->canPlaceAt(*arena.mLevel, above, FACE_UP), "a rail stands on nothing");
    }

    int facingOf(Arena &arena, const char *name, float yaw, const Vector3f &player, const Vector3i &at) {
        return BlockPlacementComponent::apply(arena.block(name), arena.mLevel, yaw, 0.0f, FACE_UP, Vector3f(), player, at)
                .mStates.getInt("facing_direction", -1);
    }

    // a dispenser turns its mouth to the player who places it, up or down when it is above or below them
    void dispensersFaceThePlayer(Arena &arena) {
        const Vector3i at(37, 70, 9);
        const Vector3f south(37.5f, 70.0f, 13.5f);
        for (const char *name: {"minecraft:dispenser", "minecraft:dropper"}) {
            require(facingOf(arena, name, 180.0f, south, at) == FACE_SOUTH, "looking north, it does not face south");
            require(facingOf(arena, name, 0.0f, Vector3f(37.5f, 70.0f, 5.5f), at) == FACE_NORTH,
                    "looking south, it does not face north");
            require(facingOf(arena, name, 90.0f, Vector3f(41.5f, 70.0f, 9.5f), at) == FACE_EAST,
                    "looking west, it does not face east");
            require(facingOf(arena, name, -90.0f, Vector3f(33.5f, 70.0f, 9.5f), at) == FACE_WEST,
                    "looking east, it does not face west");
            require(facingOf(arena, name, 180.0f, Vector3f(37.5f, 71.0f, 9.5f), at) == FACE_UP,
                    "under the feet, it does not face up");
            require(facingOf(arena, name, 180.0f, Vector3f(37.5f, 68.0f, 9.5f), at) == FACE_DOWN,
                    "above the head, it does not face down");
            // the height a client sends, next to it on the same floor
            require(facingOf(arena, name, 180.0f, Vector3f(37.5f, 70.00002f, 10.5f), at) == FACE_SOUTH,
                    "a hair above the floor, it faces up");
        }
    }

    void leavesHoldToTheirLog(Arena &arena) {
        const Vector3i log(36, 66, 5);
        const Vector3i leaf(39, 66, 2);
        BlockState leaves = arena.block("minecraft:oak_leaves");
        leaves.mStates.putByte("update_bit", 1);
        arena.set(log, arena.block("minecraft:oak_log"));
        for (const Vector3i &position: {Vector3i(37, 66, 5), Vector3i(38, 66, 5), Vector3i(38, 66, 4),
                                        Vector3i(38, 66, 3), Vector3i(39, 66, 3), leaf})
            arena.set(position, leaves);

        const Block *block = VanillaBlocks::fromIdentifier("minecraft:oak_leaves");
        block->onRandomTick(arena.mOwner, *arena.mLevel, leaf, arena.at(leaf));
        require(arena.at(leaf).mName == leaves.mName && arena.at(leaf).mStates.getByte("update_bit") == 0,
                "leaves six steps from their log decayed");

        arena.set(log, arena.block("minecraft:air"));
        arena.set(leaf, leaves);
        block->onRandomTick(arena.mOwner, *arena.mLevel, leaf, arena.at(leaf));
        require(arena.at(leaf).mName == "minecraft:air", "leaves without a log stayed");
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
        EntityDefinitions::initialize();
        Arena arena;
        attached(arena);
        heldByNothing(arena);
        plants(arena);
        railsStandOnPistons(arena);
        dispensersFaceThePlayer(arena);
        leavesHoldToTheirLog(arena);
        floweringLeaves(arena);
        columns(arena);
        stacks(arena);
        placedOnWalls(arena);
        placedInSeagrass(arena);
        heldPlacement(arena);
    } catch (const std::exception &error) {
        std::cout << "Block support regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

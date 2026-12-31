#include "Core/Event/EventBus.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/VanillaBlocks.h"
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
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the spawn chunk keeps its generated terrain: the cases stay in the empty chunks east of it
    struct Arena {
        ServerNetworkHandler mOwner{"Plants", "", 1};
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
            const NetworkIdentifier id("plants", 9011);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, 9011).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(Vector3f(30.5f, 100.0f, 0.5f));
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

        void hold(const char *identifier) {
            mPlayer->getInventory().setItemInHand(identifier == nullptr ? ItemStack::air()
                                                                        : mOwner.createItemStack(identifier, 1));
        }

        bool interact(const Vector3i &position) {
            const BlockState state = at(position);
            return VanillaBlocks::fromIdentifier(state.mName)->onInteract(mOwner, *mPlayer, position, state);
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

        int32_t dropped(const char *identifier) {
            int32_t count = 0;
            for (const auto &item: mOwner.getItemEntities()) {
                const ItemStack &stack = item->getItem();
                if (!stack.isAir() && stack.mDefinition != nullptr && stack.mDefinition->getIdentifier() == identifier)
                    count += stack.mCount;
            }
            return count;
        }
    };

    void melonByHand(Arena &arena) {
        const Vector3i melon(30, 101, 2);
        arena.hold(nullptr);
        arena.mPlayer->setOnGround(true);
        arena.mPlayer->setRotation(Vector3f(0, 0, 0));
        const auto harvest = [&]() {
            arena.mLevel->setBlock(melon, arena.block("minecraft:melon_block"), false);
            const int32_t before = arena.dropped("minecraft:melon_slice");
            BlockActionHandler::startBreakingBlock(arena.mOwner, *arena.mPlayer, melon, 1);
            require(arena.mPlayer->isBreakingBlock(), "empty hand could not start breaking a melon");
            const double speed = arena.mPlayer->getBreakSpeed();
            arena.mPlayer->startBreakingBlock(melon, 1, speed, arena.mOwner.getCurrentTick() - 30);
            arena.mPlayer->addBreakProgress(30.0 * speed);
            BlockActionHandler::completeBreakingBlock(arena.mOwner, *arena.mPlayer, melon);
            require(arena.at(melon).mName == "minecraft:air", "melon remained after a full break");
            return arena.dropped("minecraft:melon_slice") - before;
        };

        const int32_t direct = harvest();
        require(direct >= 3 && direct <= 7, "hand-broken melon did not spawn three to seven slices");
        auto &destroy = arena.mOwner.getEventBus().before().mPlayerDestroyBlock;
        int32_t observed = 0;
        const auto token = destroy.subscribe([&](PlayerDestroyBlockBeforeEvent &event) {
            if (event.mDrops.size() == 1)
                observed = event.mDrops.front().mCount;
        });
        const int32_t withListener = harvest();
        destroy.unsubscribe(token);
        require(withListener >= 3 && withListener <= 7 && observed == withListener,
                "observing the break changed the melon drops");
        arena.mLevel->getGameRules().setFromString("dotiledrops", "false");
        require(harvest() == 0, "melon ignored disabled tile drops");
        arena.mLevel->getGameRules().setFromString("dotiledrops", "true");
    }

    // a click takes the berries of the last two stages and leaves the bush at its second one
    void sweetBerries(Arena &arena) {
        const Vector3i bush(20, 100, 0);
        arena.mLevel->setBlock(Vector3i(20, 99, 0), arena.block("minecraft:grass_block"), false);
        const auto grow = [&](int32_t growth) {
            Tag states = arena.block("minecraft:sweet_berry_bush").mStates;
            states.putInt("growth", growth);
            arena.mLevel->setBlock(bush, BlockState("minecraft:sweet_berry_bush", states), false);
        };
        const auto growth = [&] { return arena.at(bush).mStates.getInt("growth", -1); };

        arena.hold(nullptr);
        for (int32_t young = 0; young < 2; ++young) {
            grow(young);
            require(!arena.interact(bush) && growth() == young, "a bush without berries was picked");
        }
        require(arena.dropped("minecraft:sweet_berries") == 0, "a bush without berries dropped some");

        for (int32_t ripe = 2; ripe <= 3; ++ripe) {
            for (int32_t attempt = 0; attempt < 20; ++attempt) {
                const int32_t before = arena.dropped("minecraft:sweet_berries");
                grow(ripe);
                require(arena.interact(bush) && growth() == 1, "a picked bush did not go back to its second stage");
                const int32_t berries = arena.dropped("minecraft:sweet_berries") - before;
                require(berries >= ripe - 1 && berries <= ripe,
                        "stage " + std::to_string(ripe) + " gave " + std::to_string(berries) + " berries");
            }
        }

        arena.hold("minecraft:bone_meal");
        grow(2);
        require(!arena.interact(bush) && growth() == 2, "bone meal picked a bush that still grows");
        grow(3);
        require(arena.interact(bush) && growth() == 1, "bone meal in hand kept a full bush from being picked");
    }

    // one glow berry, and a bare vine that starts growing again
    void glowBerries(Arena &arena) {
        const Vector3i vine(23, 100, 0);
        arena.hold(nullptr);
        for (const char *name: {"minecraft:cave_vines_head_with_berries", "minecraft:cave_vines_body_with_berries"}) {
            const int32_t before = arena.dropped("minecraft:glow_berries");
            Tag states = arena.block(name).mStates;
            states.putInt("growing_plant_age", 7);
            arena.mLevel->setBlock(vine, BlockState(name, states), false);
            require(arena.interact(vine), std::string(name) + " was not picked");
            require(arena.at(vine) == arena.block("minecraft:cave_vines"), std::string(name) + " kept its berries");
            require(arena.dropped("minecraft:glow_berries") == before + 1,
                    std::string(name) + " did not drop one berry");
        }
        require(!arena.interact(vine), "a bare vine was picked");
    }

    void sugarCaneWaterAndGrowth(Arena &arena) {
        const Vector3i soil(36, 99, 6);
        const Vector3i water(37, 99, 6);
        const Vector3i base(36, 100, 6);
        const Vector3i tip(36, 101, 6);
        const Vector3i above(36, 102, 6);
        const BlockState cane = arena.block("minecraft:reeds");
        const BlockState source = arena.block("minecraft:water");
        const BlockState air = arena.block("minecraft:air");
        const Block *reeds = VanillaBlocks::fromState(cane);
        const auto tick = [&](const Vector3i &position) {
            reeds->onRandomTick(arena.mOwner, *arena.mLevel, position, arena.at(position));
        };

        arena.mLevel->setBlock(soil, arena.block("minecraft:sand"), false);
        arena.mLevel->setBlock(water, source, false);
        arena.mLevel->setBlock(base, cane, false);
        arena.mLevel->setBlock(tip, cane, false);
        tick(base);
        require(arena.at(base) == cane, "the bottom cane aged while the tip was above it");
        for (int i = 0; i < 16; ++i)
            tick(tip);
        require(arena.at(above) == cane && arena.at(tip) == cane, "the cane tip did not grow and reset its age");

        // the water touches the soil diagonally from the cane, so its removal need not notify the plant
        arena.mLevel->setBlock(water, air, false);
        require(arena.at(base) == cane, "the cane disappeared before its random tick");
        const int32_t before = arena.dropped("minecraft:sugar_cane");
        tick(base);
        require(arena.at(base) == air && arena.at(tip) == air && arena.at(above) == air,
                "the cane did not uproot after losing its water");
        require(arena.dropped("minecraft:sugar_cane") == before + 3, "the uprooted cane did not drop three items");

        arena.mLevel->setBlock(water, arena.block("minecraft:oak_slab"), false);
        arena.mLevel->setBlockStateAtLayer(water.x, water.y, water.z, 1, source);
        require(reeds->canPlaceAt(*arena.mLevel, base, 1), "a waterlogged slab did not irrigate the cane site");
        arena.mLevel->setBlock(base, cane, false);
        tick(base);
        require(arena.at(base).mStates.getInt("age", -1) == 1, "cane next to a waterlogged slab did not grow");

        const Vector3i border(63, 100, 6);
        arena.mLevel->setBlock(Vector3i(63, 99, 6), arena.block("minecraft:sand"), false);
        arena.mLevel->setBlock(border, cane, false);
        require(!reeds->canPlaceAt(*arena.mLevel, border, 1), "unloaded water let a player plant cane");
        tick(border);
        require(arena.at(border) == cane, "cane aged or uprooted beside a chunk that may still hold water");
    }

    void netherVinesGrow(Arena &arena) {
        const auto check = [&](const char *name, const char *age, const Vector3i &position, int direction) {
            BlockState initial = arena.block(name);
            initial.mStates.putInt(age, 24);
            const Block *vine = VanillaBlocks::fromState(initial);
            const Vector3i support(position.x, position.y - direction, position.z);
            const Vector3i next(position.x, position.y + direction, position.z);
            const Vector3i beyond(position.x, position.y + 2 * direction, position.z);
            arena.mLevel->setBlock(support, arena.block("minecraft:netherrack"), false);
            arena.mLevel->setBlock(position, initial, false);
            require(vine->hasRandomTick(), std::string(name) + " was not eligible for random ticks");
            for (int i = 0; i < 512 && arena.at(next).mName == "minecraft:air"; ++i)
                vine->onRandomTick(arena.mOwner, *arena.mLevel, position, arena.at(position));
            require(arena.at(next).mName == name && arena.at(next).mStates.getInt(age, -1) == 25,
                    std::string(name) + " did not grow in its direction and age its new tip");
            for (int i = 0; i < 512; ++i)
                vine->onRandomTick(arena.mOwner, *arena.mLevel, next, arena.at(next));
            require(arena.at(beyond).mName == "minecraft:air", std::string(name) + " grew beyond age 25");
        };
        check("minecraft:twisting_vines", "twisting_vines_age", Vector3i(39, 100, 8), 1);
        check("minecraft:weeping_vines", "weeping_vines_age", Vector3i(41, 100, 8), -1);
    }

    void trimGrowingPlants(Arena &arena) {
        const Vector3f originalPosition = arena.mPlayer->getPosition();
        const Vector3f originalRotation = arena.mPlayer->getRotation();
        arena.mPlayer->setRotation(Vector3f(0.0f, -90.0f, 0.0f));
        const BlockState water = arena.block("minecraft:water");
        const auto check = [&](const char *name, const char *age, int32_t z, int32_t direction) {
            const Vector3i body(33, 100, z);
            const Vector3i tip(body.x, body.y + direction, z);
            const Vector3i beyond(body.x, body.y + 2 * direction, z);
            arena.mPlayer->setPosition(Vector3f(31.5f, 99.0f, (float) z + 0.5f));
            arena.hold("minecraft:shears");
            BlockState plant = arena.block(name);
            plant.mStates.putInt(age, 7);
            arena.mLevel->setBlock(Vector3i(body.x, body.y - direction, z), arena.block("minecraft:stone"), false);
            arena.mLevel->setBlock(body, plant, false);
            arena.mLevel->setBlock(tip, plant, false);
            const bool kelp = plant.mName == "minecraft:kelp";
            if (kelp) {
                arena.mLevel->setBlockStateAtLayer(body.x, body.y, body.z, 1, water);
                arena.mLevel->setBlockStateAtLayer(tip.x, tip.y, tip.z, 1, water);
                arena.mLevel->setBlock(beyond, water, false);
            }

            require(!arena.click(body, 4) && arena.at(body) == plant
                            && arena.mPlayer->getInventory().getItemInHand().mDamage == 0,
                    std::string(name) + " wore shears on the body");
            require(arena.click(tip, 4), std::string(name) + " tip did not accept shears");
            require(arena.at(tip).mName == name && arena.at(tip).mStates.getInt(age, -1) == 25
                            && arena.mPlayer->getInventory().getItemInHand().mDamage == 1,
                    std::string(name) + " tip did not age to 25 and wear the shears once");
            if (kelp)
                require(arena.mLevel->getLiquidInfo(tip.x, tip.y, tip.z).water, "trimmed kelp lost its water");
            const Block *block = VanillaBlocks::fromState(plant);
            for (int i = 0; i < 512; ++i)
                block->onRandomTick(arena.mOwner, *arena.mLevel, tip, arena.at(tip));
            require(arena.at(beyond).mName == (kelp ? "minecraft:water" : "minecraft:air"),
                    std::string(name) + " grew after trimming");
        };
        check("minecraft:kelp", "kelp_age", 2, 1);
        check("minecraft:twisting_vines", "twisting_vines_age", 4, 1);
        check("minecraft:weeping_vines", "weeping_vines_age", 6, -1);
        check("minecraft:cave_vines", "growing_plant_age", 8, -1);

        const Vector3i berries(33, 99, 8);
        BlockState ripe = arena.block("minecraft:cave_vines_head_with_berries");
        ripe.mStates.putInt("growing_plant_age", 7);
        arena.hold("minecraft:shears");
        arena.mLevel->setBlock(berries, ripe, false);
        const int32_t before = arena.dropped("minecraft:glow_berries");
        require(arena.click(berries, 3) && arena.at(berries).mName == "minecraft:cave_vines"
                        && arena.dropped("minecraft:glow_berries") == before + 1
                        && arena.mPlayer->getInventory().getItemInHand().mDamage == 0,
                "picking glow berries while holding shears also trimmed them");
        arena.mLevel->setBlock(berries, ripe, false);
        arena.mPlayer->getFlags().set(ActorFlag::Sneaking, true);
        require(arena.click(berries, 2) && arena.at(berries).mName == ripe.mName
                        && arena.at(berries).mStates.getInt("growing_plant_age", -1) == 25
                        && arena.dropped("minecraft:glow_berries") == before + 1
                        && arena.mPlayer->getInventory().getItemInHand().mDamage == 1,
                "trimming while sneaking picked glow berries or failed to trim");
        arena.mPlayer->getFlags().set(ActorFlag::Sneaking, false);
        arena.mPlayer->setRotation(originalRotation);
        arena.mPlayer->setPosition(originalPosition);
    }

    // a pad goes on top of the water that was clicked, and stays on still water or melting ice alone
    void lilyPads(Arena &arena) {
        arena.mPlayer->setGameType((int32_t) GameType::Creative);
        arena.hold("minecraft:waterlily");
        const char *const holding[] = {"minecraft:water", "minecraft:ice", "minecraft:frosted_ice",
                                       "minecraft:brittle_ice"};
        const char *const refusing[] = {"minecraft:packed_ice", "minecraft:blue_ice", "minecraft:grass_block",
                                        "minecraft:lava"};
        int32_t z = -2;
        for (const char *name: holding) {
            const Vector3i support(31, 100, z++);
            const Vector3i pad(support.x, support.y + 1, support.z);
            arena.mLevel->setBlock(support, arena.block(name), false);
            require(arena.click(support, 1), std::string("no lily pad could be placed on ") + name);
            require(arena.at(support).mName == name && arena.at(pad).mName == "minecraft:waterlily",
                    std::string("the lily pad did not go on top of ") + name);
        }
        for (const char *name: refusing) {
            const Vector3i support(31, 100, z++);
            const Vector3i pad(support.x, support.y + 1, support.z);
            arena.mLevel->setBlock(support, arena.block(name), false);
            require(!arena.click(support, 1) && arena.at(pad).mName == "minecraft:air",
                    std::string("a lily pad was placed on ") + name);
        }

        const Vector3i flowing(29, 100, -2);
        Tag states = arena.block("minecraft:water").mStates;
        states.putInt("liquid_depth", 3);
        arena.mLevel->setBlock(flowing, BlockState("minecraft:water", states), false);
        require(!arena.click(flowing, 1), "a lily pad was placed on flowing water");

        const Vector3i pad(31, 101, -2);
        arena.mLevel->setBlock(Vector3i(31, 100, -2), arena.block("minecraft:air"), true);
        require(arena.at(pad).mName == "minecraft:air", "a lily pad stayed without its water");
        arena.mPlayer->setGameType((int32_t) GameType::Survival);
    }

    // ice broken by hand turns into water over a block or a liquid, and what rests on it stays
    void brokenIce(Arena &arena) {
        const Vector3i floor(35, 99, 0);
        const Vector3i ice(35, 100, 0);
        const auto breakOver = [&](const char *name, const char *below) {
            arena.mLevel->setBlock(floor, arena.block(below), false);
            arena.mLevel->setBlock(ice, arena.block(name), false);
            BlockActionHandler::breakBlock(arena.mOwner, *arena.mPlayer, ice);
            const BlockState left = arena.at(ice);
            require(LiquidView(left).isWater() || left.mName == "minecraft:air",
                    std::string("breaking ") + name + " left " + left.mName);
            return LiquidView(left).isWater();
        };

        arena.hold(nullptr);
        require(breakOver("minecraft:ice", "minecraft:stone"), "ice broken over stone left no water");
        require(breakOver("minecraft:ice", "minecraft:water"), "ice broken over water left no water");
        require(breakOver("minecraft:frosted_ice", "minecraft:stone"), "frosted ice broken by hand left no water");
        require(!breakOver("minecraft:ice", "minecraft:air"), "ice broken over air left water");
        require(!breakOver("minecraft:ice", "minecraft:short_grass"), "ice broken over grass left water");
        for (const char *name: {"minecraft:packed_ice", "minecraft:blue_ice", "minecraft:brittle_ice"})
            require(!breakOver(name, "minecraft:stone"), std::string(name) + " left water");

        const Vector3i pad(35, 101, 0);
        arena.mLevel->setBlock(ice, arena.block("minecraft:ice"), false);
        arena.mLevel->setBlock(pad, arena.block("minecraft:waterlily"), false);
        require(breakOver("minecraft:ice", "minecraft:stone") && arena.at(pad).mName == "minecraft:waterlily",
                "the lily pad on the ice did not stay on its water");
        arena.mLevel->setBlock(pad, arena.block("minecraft:air"), false);

        ItemStack pickaxe = arena.mOwner.createItemStack("minecraft:diamond_pickaxe", 1);
        arena.mPlayer->getInventory().setItemInHand(pickaxe);
        require(breakOver("minecraft:ice", "minecraft:stone"), "ice broken with a pickaxe left no water");
        ItemEnchantments::write(pickaxe, {{EnchantmentIds::SILK_TOUCH, 1}});
        arena.mPlayer->getInventory().setItemInHand(pickaxe);
        require(!breakOver("minecraft:ice", "minecraft:stone"), "ice taken with Silk Touch left water");

        arena.hold(nullptr);
        arena.mPlayer->setGameType((int32_t) GameType::Creative);
        require(!breakOver("minecraft:ice", "minecraft:stone"), "ice broken in creative left water");
        arena.mPlayer->setGameType((int32_t) GameType::Survival);
    }

    // water that reaches one block of a plant takes what stood on it too, and a tall flower drops once
    void washedPlants(Arena &arena) {
        arena.mLevel->setActiveColumns({BlockTickingQueue::column(2, -1), BlockTickingQueue::column(2, 0),
                                        BlockTickingQueue::column(3, -1), BlockTickingQueue::column(3, 0)});
        const auto flower = [&](const Vector3i &position) {
            Tag states = arena.block("minecraft:sunflower").mStates;
            states.putByte("upper_block_bit", 0);
            arena.mLevel->setBlock(position, BlockState("minecraft:sunflower", states), false);
            states.putByte("upper_block_bit", 1);
            arena.mLevel->setBlock(Vector3i(position.x, position.y + 1, position.z),
                                   BlockState("minecraft:sunflower", states), false);
        };
        const auto ground = [&](int32_t centre) {
            for (int32_t dx = -6; dx <= 6; ++dx) {
                for (int32_t z = -6; z <= 6; ++z)
                    arena.mLevel->setBlock(Vector3i(centre + dx, 99, z), arena.block("minecraft:grass_block"), false);
            }
        };
        const auto flood = [&](const Vector3i &source) {
            arena.mLevel->setBlock(source, arena.block("minecraft:water"), false);
            arena.mLevel->scheduleFluidTick(source, 5);
            for (int32_t tick = 0; tick < 12; ++tick)
                arena.mLevel->tick();
        };

        ground(40);
        flower(Vector3i(41, 100, 0));
        for (int32_t y = 100; y <= 102; ++y)
            arena.mLevel->setBlock(Vector3i(39, y, 0), arena.block("minecraft:reeds"), false);
        flood(Vector3i(40, 100, 0));
        for (const int32_t x: {39, 41}) {
            const BlockState washed = arena.at(Vector3i(x, 100, 0));
            require(LiquidView(washed).isWater(), "the water left " + washed.mName + " in its way");
        }
        require(arena.at(Vector3i(41, 101, 0)).mName == "minecraft:air", "the top of the flower stayed in the air");
        require(arena.at(Vector3i(39, 101, 0)).mName == "minecraft:air"
                        && arena.at(Vector3i(39, 102, 0)).mName == "minecraft:air",
                "the sugar cane stayed in the air");
        require(arena.dropped("minecraft:sunflower") == 1, "a flower washed from below did not drop once");

        // not at 56: a liquid waits for every chunk 8 blocks around it, and nothing is loaded from 64 on
        ground(54);
        flower(Vector3i(54, 100, 0));
        flood(Vector3i(54, 102, 0));
        require(arena.at(Vector3i(54, 100, 0)).mName != "minecraft:sunflower"
                        && arena.at(Vector3i(54, 101, 0)).mName != "minecraft:sunflower",
                "a flower washed from above kept a half");
        require(arena.dropped("minecraft:sunflower") == 2, "a flower washed from above did not drop once");
    }

    // the vine of one wall keeps the block to itself: the second wall gets none and the first loses nothing
    void vineOnTwoWalls(Arena &arena) {
        arena.mPlayer->setGameType((int32_t) GameType::Creative);
        arena.hold("minecraft:vine");
        const Vector3i corner(28, 102, 4);
        const Vector3i north(corner.x, corner.y, corner.z - 1);
        const Vector3i west(corner.x - 1, corner.y, corner.z);
        arena.mLevel->setBlock(north, arena.block("minecraft:stone"), false);
        arena.mLevel->setBlock(west, arena.block("minecraft:stone"), false);
        require(arena.click(north, 3), "no vine could be placed on a wall");
        const BlockState placed = arena.at(corner);
        require(placed.mName == "minecraft:vine" && placed.mStates.getInt("vine_direction_bits", 0) == 4,
                "the vine does not hold to the wall that was clicked");
        require(!arena.click(west, 5) && arena.at(corner) == placed, "a second vine replaced the first");
        arena.mPlayer->setGameType((int32_t) GameType::Survival);
    }

    // short grass takes no place of its own kind: it goes beside the one clicked, where it can grow
    void grassOnItself(Arena &arena) {
        const Vector3i grass(29, 101, 4);
        const Vector3i beside(30, 101, 4);
        for (const Vector3i &place: {grass, beside}) {
            arena.mLevel->setBlock(Vector3i(place.x, place.y - 1, place.z), arena.block("minecraft:dirt"), false);
            arena.mLevel->setBlock(place, arena.block("minecraft:air"), false);
        }
        arena.mLevel->setBlock(grass, arena.block("minecraft:short_grass"), false);
        arena.hold("minecraft:short_grass");
        const int count = arena.mPlayer->getInventory().getItemInHand().mCount;
        require(!arena.click(grass, 1) && arena.mPlayer->getInventory().getItemInHand().mCount == count,
                "short grass was placed over short grass");
        require(arena.click(grass, 5) && arena.at(beside).mName == "minecraft:short_grass",
                "short grass was not placed beside the one clicked");
        arena.hold("minecraft:short_grass");
        require(!arena.click(Vector3i(beside.x, beside.y - 1, beside.z), 1),
                "short grass was placed over the one on the block clicked");

        arena.hold("minecraft:fern");
        require(arena.click(grass, 1) && arena.at(grass).mName == "minecraft:fern",
                "another plant no longer takes the place of short grass");
    }

    // both halves are placed and broken together, each keeping the water it was placed in
    void smallDripleaf(Arena &arena) {
        const char *const leaf = "minecraft:small_dripleaf_block";
        const auto fill = [&](const Vector3i &soil, const char *name, const char *lower, const char *upper) {
            arena.mLevel->setBlock(soil, arena.block(name), false);
            arena.mLevel->setBlock(Vector3i(soil.x, soil.y + 1, soil.z), arena.block(lower), false);
            arena.mLevel->setBlock(Vector3i(soil.x, soil.y + 2, soil.z), arena.block(upper), false);
        };
        const auto isPlaced = [&](const Vector3i &soil) {
            const BlockState lower = arena.at(Vector3i(soil.x, soil.y + 1, soil.z));
            const BlockState upper = arena.at(Vector3i(soil.x, soil.y + 2, soil.z));
            return lower.mName == leaf && upper.mName == leaf && lower.mStates.getByte("upper_block_bit", 1) == 0
                   && upper.mStates.getByte("upper_block_bit", 0) == 1
                   && lower.mStates.getString("minecraft:cardinal_direction")
                              == upper.mStates.getString("minecraft:cardinal_direction");
        };
        arena.mPlayer->setGameType((int32_t) GameType::Creative);
        arena.hold(leaf);

        const Vector3i clay(28, 100, 8);
        fill(clay, "minecraft:clay", "minecraft:air", "minecraft:air");
        require(arena.click(clay, 1) && isPlaced(clay), "a small dripleaf was not placed with both halves");
        BlockActionHandler::breakBlock(arena.mOwner, *arena.mPlayer, Vector3i(clay.x, clay.y + 1, clay.z));
        require(arena.at(Vector3i(clay.x, clay.y + 1, clay.z)).mName == "minecraft:air"
                        && arena.at(Vector3i(clay.x, clay.y + 2, clay.z)).mName == "minecraft:air",
                "breaking a half left the other one");

        const Vector3i pond(26, 100, 8);
        fill(pond, "minecraft:dirt", "minecraft:water", "minecraft:water");
        require(arena.click(pond, 1) && isPlaced(pond), "a small dripleaf was not placed under water");
        for (int32_t y = pond.y + 1; y <= pond.y + 2; ++y) {
            const BlockState water = arena.mLevel->getBlockStateAtLayer(pond.x, y, pond.z, 1);
            require(LiquidView(water).isWater(), "a half of the small dripleaf lost its water");
        }

        const Vector3i dry(24, 100, 8);
        fill(dry, "minecraft:dirt", "minecraft:air", "minecraft:air");
        require(!arena.click(dry, 1), "a small dripleaf was placed on dry dirt");
        const Vector3i low(22, 100, 8);
        fill(low, "minecraft:clay", "minecraft:air", "minecraft:stone");
        require(!arena.click(low, 1), "a small dripleaf was placed without room for its top");
        arena.mPlayer->setGameType((int32_t) GameType::Survival);
    }

    // a pack block with no collision box grows on dry farmland as a crop does, a full one packs it down
    void packCropOnFarmland(Arena &arena) {
        CustomBlockDefinition crop;
        crop.mIdentifier = "test:crop";
        crop.mCollision.mEnabled = false;
        CustomBlockDefinition cube;
        cube.mIdentifier = "test:cube";
        for (const CustomBlockDefinition *block: {&crop, &cube})
            require(CustomContentRegistry::getInstance().registerBlock(*block, arena.mOwner.getItemDefinitions(),
                                                                       arena.mOwner.getBlockDefinitions()) != nullptr,
                    "a pack block was not registered");

        const Vector3i soil(28, 100, -8);
        const auto soilUnder = [&](const char *above) {
            const BlockState farmland = arena.block("minecraft:farmland");
            arena.mLevel->setBlock(Vector3i(soil.x, soil.y + 1, soil.z), arena.block("minecraft:air"), false);
            arena.mLevel->setBlock(soil, farmland, false);
            arena.mLevel->setBlock(Vector3i(soil.x, soil.y + 1, soil.z), BlockState(above), true);
            const Block *block = VanillaBlocks::fromIdentifier("minecraft:farmland");
            if (arena.at(soil).mName == "minecraft:farmland")
                block->onRandomTick(arena.mOwner, *arena.mLevel, soil, arena.at(soil));
            return arena.at(soil).mName;
        };
        require(soilUnder("test:crop") == "minecraft:farmland", "a pack crop lost the farmland under it");
        require(soilUnder("test:cube") == "minecraft:dirt", "a full pack block left the farmland under it");
        require(soilUnder("minecraft:air") == "minecraft:dirt", "bare dry farmland stayed");
    }

    // spreads over stone in the dark and over mycelium in the light, up to five in an area; not over lit grass
    void mushroomsSpread(Arena &arena) {
        const auto spread = [&](const char *floor, bool dark) {
            for (int32_t x = 17; x <= 31; ++x) {
                for (int32_t z = 1; z <= 14; ++z) {
                    arena.mLevel->setBlock(Vector3i(x, 129, z), BlockState(floor), false);
                    arena.mLevel->setBlock(Vector3i(x, 130, z), BlockState("minecraft:air"), false);
                    arena.mLevel->setBlock(Vector3i(x, 131, z), BlockState(dark ? "minecraft:stone" : "minecraft:air"),
                                           false);
                }
            }
            LevelChunk *chunk = arena.mLevel->peekChunkPtr(1, 0);
            for (int32_t x = 0; x < 16; ++x) {
                for (int32_t z = 0; z < 16; ++z) {
                    chunk->setSkyLight(x, 130, z, dark ? 0 : 15);
                    chunk->setBlockLight(x, 130, z, 0);
                }
            }
            const Vector3i first(24, 130, 7);
            arena.mLevel->setBlock(first, VanillaBlocks::BROWN_MUSHROOM().toBlockState(), false);
            const Block *block = VanillaBlocks::fromIdentifier("minecraft:brown_mushroom");
            for (int tick = 0; tick < 20000; ++tick)
                block->onRandomTick(arena.mOwner, *arena.mLevel, first, arena.at(first));
            int32_t count = 0;
            for (int32_t x = 20; x <= 28; ++x) {
                for (int32_t z = 3; z <= 11; ++z)
                    count += arena.at(Vector3i(x, 130, z)).mName == "minecraft:brown_mushroom";
            }
            return count;
        };
        require(spread("minecraft:stone", true) == 5, "a mushroom did not spread to five on dark stone");
        require(spread("minecraft:mycelium", false) == 5, "a mushroom did not spread to five on lit mycelium");
        require(spread("minecraft:grass_block", false) == 1, "a mushroom spread over lit grass");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-plants-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        Arena arena;
        sweetBerries(arena);
        glowBerries(arena);
        sugarCaneWaterAndGrowth(arena);
        netherVinesGrow(arena);
        trimGrowingPlants(arena);
        lilyPads(arena);
        brokenIce(arena);
        washedPlants(arena);
        vineOnTwoWalls(arena);
        grassOnItself(arena);
        smallDripleaf(arena);
        packCropOnFarmland(arena);
        melonByHand(arena);
        mushroomsSpread(arena);
    } catch (const std::exception &error) {
        std::cout << "Plant block regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

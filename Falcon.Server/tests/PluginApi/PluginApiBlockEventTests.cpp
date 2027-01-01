#include "PluginApiTestSupport.h"

#include "Network/Handler/BlockActionHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/CoralBlock.h"
#include "World/Level/Block/ObsidianBlock.h"
#include "World/Level/Block/RespawnAnchorBlock.h"
#include "World/Level/Block/Systems/DetectorSystem.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/VanillaBlocks.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Item;
        using falcon::Vec3;

        const char *const AIR = "minecraft:air";

        const Block &blockAt(Server &server, const Vector3i &position) {
            const Block *block = VanillaBlocks::fromState(
                    server.mLevel.getBlockState(position.x, position.y, position.z));
            require(block != nullptr, "no block class");
            return *block;
        }

        void randomTick(Server &server, const Vector3i &position) {
            const BlockState state = server.mLevel.getBlockState(position.x, position.y, position.z);
            blockAt(server, position).onRandomTick(server.mOwner, server.mLevel, position, state);
        }

        void boneMeal(Server &server, const Vector3i &position) {
            server.hold("bone_meal", 64);
            ServerTickProbe::wait(server.mOwner, 20);
            server.clickBlock(server.mPlayer, position);
        }

        bool isWorld(Server &server, const falcon::Level &level) {
            return level.handle() == server.world().handle();
        }

        void breaking(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "dirt");
            server.hold("iron_shovel");
            bool refuse = true;
            Watch<falcon::BlockBreakEvent> broken([&](falcon::BlockBreakEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 100, 2)
                                && event.blockName() == "minecraft:dirt",
                        "the block");
                require(event.drops().size() == 1 && event.drops()[0].identifier() == "minecraft:dirt"
                                && event.experience() == 0,
                        "what a block of dirt drops");
                event.setDrops({*Item::create("diamond", 2), *Item::create("emerald")});
                event.setExperience(3);
                require(event.drops().size() == 2 && event.experience() == 3, "the drops were not replaced");
                event.setCancelled(refuse);
            });
            Watch<falcon::BlockBreakAfterEvent> after([&](falcon::BlockBreakAfterEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 100, 2)
                                && event.blockName() == "minecraft:dirt" && event.itemBefore().damage() == 0
                                && event.itemAfter().damage() == 1,
                        "the block broken");
            });
            BlockActionHandler::breakBlock(server.mOwner, server.mPlayer, Vector3i(4, 100, 2));
            same(server.blockAt(Vector3i(4, 100, 2)), std::string("minecraft:dirt"), "the dirt after a refusal");
            after.expect(0, "a block that stands");
            refuse = false;
            BlockActionHandler::breakBlock(server.mOwner, server.mPlayer, Vector3i(4, 100, 2));
            broken.expect(2, "the breaks");
            after.expect(1, "the broken block");
            require(server.blockAt(Vector3i(4, 100, 2)) == AIR, "the dirt still stands");
            const auto &items = server.mOwner.getItemEntities();
            require(items.size() == 2 && items[0]->getItem().mDefinition->getIdentifier() == "minecraft:diamond"
                            && items[0]->getItem().mCount == 2,
                    "the drops are not the plugin's");

            Watch<falcon::PlayerStartBreakingBlockEvent> start([&](falcon::PlayerStartBreakingBlockEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 99, 2)
                                && event.face() == 1,
                        "the start");
            });
            Watch<falcon::PlayerHitBlockEvent> punch([&](falcon::PlayerHitBlockEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 99, 2) && event.face() == 1
                                && event.blockName() == "minecraft:stone",
                        "the punch");
            });
            Watch<falcon::PlayerCancelBreakingBlockEvent> stop([&](falcon::PlayerCancelBreakingBlockEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 99, 2) && event.face() == 1
                                && event.progress() >= 0 && event.progress() < 1,
                        "the end");
            });
            BlockActionHandler::startBreakingBlock(server.mOwner, server.mPlayer, Vector3i(4, 99, 2), 1);
            start.expect(1, "the start");
            punch.expect(1, "the punch");
            BlockActionHandler::stopBreakingBlock(server.mOwner, server.mPlayer);
            stop.expect(1, "the end");
        }

        void placing(Server &server) {
            server.hold("dirt", 5);
            bool refuse = true;
            Watch<falcon::BlockPlaceEvent> place([&](falcon::BlockPlaceEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 100, 2)
                                && event.blockName() == "minecraft:dirt",
                        "the block");
                event.setCancelled(refuse);
            });
            Watch<falcon::BlockPlaceAfterEvent> after([&](falcon::BlockPlaceAfterEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 100, 2)
                                && event.blockName() == "minecraft:dirt",
                        "the block placed");
            });
            Watch<falcon::PlayerInteractBlockEvent> interact([&](falcon::PlayerInteractBlockEvent &event) {
                require(event.player().name() == "Tester" && event.position() == BlockPos(4, 99, 2)
                                && event.face() == 1,
                        "the click");
            });
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            require(server.blockAt(Vector3i(4, 100, 2)) == AIR && server.player().inventory().heldItem()->count() == 5,
                    "a refused block was placed");
            after.expect(0, "a block nobody placed");
            refuse = false;
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            place.expect(2, "the blocks");
            after.expect(1, "the block placed");
            interact.expect(2, "the clicks");
            require(server.blockAt(Vector3i(4, 100, 2)) == "minecraft:dirt"
                            && server.player().inventory().heldItem()->count() == 4,
                    "the block was not placed");
            Watch<falcon::PlayerInteractBlockEvent> veto(
                    [&](falcon::PlayerInteractBlockEvent &event) { event.cancel(); });
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            place.expect(0, "the block of a refused click");
        }

        void growth(Server &server) {
            server.mLevel.setBlockState(4, 99, 4, BlockState("minecraft:farmland"));
            server.setBlock(Vector3i(4, 100, 4), "wheat");
            bool refuse = true;
            Watch<falcon::BlockGrowEvent> grow([&](falcon::BlockGrowEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 100, 4)
                                && event.blockName() == "minecraft:wheat"
                                && event.previousBlockName() == "minecraft:wheat",
                        "what grows");
                event.setCancelled(refuse);
            });
            const auto age = [&] { return server.mLevel.getBlockState(4, 100, 4).mStates.getInt("growth", -1); };
            boneMeal(server, Vector3i(4, 100, 4));
            grow.expect(1, "the refused wheat");
            same(age(), 0, "the wheat after a refusal");
            refuse = false;
            boneMeal(server, Vector3i(4, 100, 4));
            grow.expect(1, "the wheat");
            require(age() > 0, "the wheat did not grow");

            for (int32_t x = 7; x <= 9; ++x) {
                for (int32_t z = 7; z <= 9; ++z)
                    server.mLevel.setBlockState(x, 99, z, BlockState("minecraft:dirt"));
            }
            server.mLevel.setBlockState(8, 99, 8, BlockState("minecraft:grass_block"));
            refuse = true;
            Watch<falcon::BlockSpreadEvent> spread([&](falcon::BlockSpreadEvent &event) {
                require(isWorld(server, event.level()) && event.source() == Vec3(8, 99, 8)
                                && event.blockName() == "minecraft:grass_block"
                                && event.previousBlockName() == "minecraft:dirt" && event.position().y == 99,
                        "what spreads");
                event.setCancelled(refuse);
            });
            const auto grass = [&] {
                falcon::BlockFilter filter;
                filter.types = {"grass_block"};
                return server.world().blocks({7, 99, 7}, {9, 99, 9}, filter).size();
            };
            for (int attempt = 0; attempt < 5000 && spread.calls() == 0; ++attempt)
                randomTick(server, Vector3i(8, 99, 8));
            spread.expect(1, "the refused grass");
            same(grass(), (size_t) 1, "the grass after a refusal");
            refuse = false;
            for (int attempt = 0; attempt < 5000 && spread.calls() == 0; ++attempt)
                randomTick(server, Vector3i(8, 99, 8));
            spread.expect(1, "the grass");
            same(grass(), (size_t) 2, "the grass that spread");

            refuse = true;
            Watch<falcon::BlockFadeEvent> fade([&](falcon::BlockFadeEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(8, 99, 8)
                                && event.blockName() == "minecraft:dirt"
                                && event.previousBlockName() == "minecraft:grass_block",
                        "what fades");
                event.setCancelled(refuse);
            });
            server.setBlock(Vector3i(8, 100, 8), "stone");
            randomTick(server, Vector3i(8, 99, 8));
            same(server.blockAt(Vector3i(8, 99, 8)), std::string("minecraft:grass_block"),
                 "the grass after a refused fade");
            refuse = false;
            randomTick(server, Vector3i(8, 99, 8));
            fade.expect(2, "the fading grass");
            same(server.blockAt(Vector3i(8, 99, 8)), std::string("minecraft:dirt"), "the faded grass");
        }

        void leaves(Server &server) {
            server.mLevel.setBlockState(4, 104, 4, BlockState("minecraft:oak_leaves"));
            bool refuse = true;
            Watch<falcon::LeavesDecayEvent> decay([&](falcon::LeavesDecayEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 104, 4)
                                && event.blockName() == AIR && event.previousBlockName() == "minecraft:oak_leaves",
                        "what decays");
                event.setCancelled(refuse);
            });
            const auto wither = [&] {
                for (int attempt = 0; attempt < 20 && decay.calls() == 0; ++attempt) {
                    BlockState state = server.mLevel.getBlockState(4, 104, 4);
                    state.mStates.putByte("update_bit", 1);
                    server.mLevel.setBlockState(4, 104, 4, BlockState(state.mName, state.mStates));
                    randomTick(server, Vector3i(4, 104, 4));
                }
            };
            wither();
            decay.expect(1, "the refused decay");
            same(server.blockAt(Vector3i(4, 104, 4)), std::string("minecraft:oak_leaves"),
                 "the leaves after a refusal");
            refuse = false;
            wither();
            decay.expect(1, "the decay");
            same(server.blockAt(Vector3i(4, 104, 4)), std::string(AIR), "the decayed leaves");
        }

        void trees(Server &server) {
            server.mLevel.setBlockState(4, 99, 4, BlockState("minecraft:dirt"));
            server.setBlock(Vector3i(4, 100, 4), "oak_sapling");
            bool refuse = true;
            bool gold = false;
            Watch<falcon::StructureGrowEvent> grow([&](falcon::StructureGrowEvent &event) {
                require(isWorld(server, event.level()) && event.origin() == BlockPos(4, 100, 4) && event.player()
                                && event.player()->name() == "Tester"
                                && event.blocks().find("minecraft:oak_log") != std::string::npos,
                        "the tree");
                event.setCancelled(refuse);
                if (gold)
                    event.setBlocks(R"([[4,100,4,{"identifier":"minecraft:gold_block","states":{}}]])");
            });
            const auto fertilize = [&] {
                for (int attempt = 0; attempt < 500 && grow.calls() == 0; ++attempt)
                    boneMeal(server, Vector3i(4, 100, 4));
            };
            fertilize();
            grow.expect(1, "the refused tree");
            same(server.blockAt(Vector3i(4, 100, 4)), std::string("minecraft:oak_sapling"),
                 "the sapling after a refusal");
            refuse = false;
            gold = true;
            fertilize();
            grow.expect(1, "the tree");
            require(server.blockAt(Vector3i(4, 100, 4)) == "minecraft:gold_block"
                            && server.blockAt(Vector3i(4, 101, 4)) == AIR,
                    "the tree is not the plugin's");
        }

        void liquids(Server &server) {
            bool refuse = true;
            Watch<falcon::LiquidFlowEvent> flow([&](falcon::LiquidFlowEvent &event) {
                require(isWorld(server, event.level()) && event.source() == Vec3(8, 100, 8) && event.position().y == 100
                                && event.liquid().find("water") != std::string::npos,
                        "what flows");
                event.setCancelled(refuse);
            });
            server.setBlock(Vector3i(8, 100, 8), "flowing_water");
            server.tick(8);
            flow.atLeastOnce("the refused water");
            same(server.blockAt(Vector3i(9, 100, 8)), std::string(AIR), "the ground after a refusal");
            flow.handle(nullptr);
            server.setBlock(Vector3i(8, 100, 8), "air");
            server.setBlock(Vector3i(8, 100, 8), "flowing_water");
            server.tick(8);
            flow.atLeastOnce("the water");
            require(server.blockAt(Vector3i(9, 100, 8)).find("water") != std::string::npos, "the water does not flow");

            refuse = true;
            Watch<falcon::BlockFormEvent> form([&](falcon::BlockFormEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 100, 12)
                                && event.blockName() == "minecraft:white_concrete"
                                && event.previousBlockName() == "minecraft:white_concrete_powder",
                        "what forms: " + event.blockName());
                event.setCancelled(refuse);
            });
            server.setBlock(Vector3i(4, 100, 12), "white_concrete_powder");
            server.setBlock(Vector3i(4, 100, 13), "water");
            server.tick(8);
            form.atLeastOnce("the refused concrete");
            same(server.blockAt(Vector3i(4, 100, 12)), std::string("minecraft:white_concrete_powder"),
                 "the powder after a refusal");
            refuse = false;
            server.setBlock(Vector3i(4, 100, 13), "air");
            server.setBlock(Vector3i(4, 100, 13), "water");
            server.tick(8);
            form.atLeastOnce("the concrete");
            same(server.blockAt(Vector3i(4, 100, 12)), std::string("minecraft:white_concrete"), "the concrete");
        }

        void corals(Server &server) {
            server.mLevel.setBlockState(4, 100, 4, BlockState("minecraft:tube_coral_block"));
            bool refuse = true;
            Watch<falcon::BlockDeathEvent> death([&](falcon::BlockDeathEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 100, 4)
                                && event.blockName() == "minecraft:dead_tube_coral_block"
                                && event.previousBlockName() == "minecraft:tube_coral_block"
                                && event.newBlock().find("dead_tube_coral_block") != std::string::npos,
                        "what dies");
                event.setNewBlock(R"({"identifier":"minecraft:gold_block","states":{}})");
                event.setCancelled(refuse);
            });
            const auto dry = [&] {
                CoralBlock::dieWithoutWater(server.mLevel, Vector3i(4, 100, 4), server.mLevel.getBlockState(4, 100, 4));
            };
            dry();
            same(server.blockAt(Vector3i(4, 100, 4)), std::string("minecraft:tube_coral_block"),
                 "the coral after a refusal");
            refuse = false;
            dry();
            death.expect(2, "the dying corals");
            same(server.blockAt(Vector3i(4, 100, 4)), std::string("minecraft:gold_block"), "the plugin's block");
        }

        void eggsAndChests(Server &server) {
            server.setBlock(Vector3i(4, 100, 4), "dragon_egg");
            bool refuse = true;
            Watch<falcon::BlockTeleportEvent> teleport([&](falcon::BlockTeleportEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 100, 4)
                                && event.destination() != BlockPos(4, 100, 4),
                        "where the egg goes");
                event.setDestination({9, 100, 9});
                event.setCancelled(refuse);
            });
            const auto punch = [&] {
                const BlockState egg = server.mLevel.getBlockState(4, 100, 4);
                blockAt(server, Vector3i(4, 100, 4)).onPunch(server.mOwner, server.mPlayer, Vector3i(4, 100, 4), egg);
            };
            punch();
            same(server.blockAt(Vector3i(4, 100, 4)), std::string("minecraft:dragon_egg"), "the egg after a refusal");
            refuse = false;
            punch();
            teleport.expect(2, "the eggs");
            require(server.blockAt(Vector3i(4, 100, 4)) == AIR
                            && server.blockAt(Vector3i(9, 100, 9)) == "minecraft:dragon_egg",
                    "the egg is not where the plugin sent it");

            refuse = true;
            Watch<falcon::ChestPairEvent> pair([&](falcon::ChestPairEvent &event) {
                const BlockPos first(2, 100, 4);
                const BlockPos second(3, 100, 4);
                require(isWorld(server, event.level())
                                && ((event.position() == first && event.partner() == second)
                                    || (event.position() == second && event.partner() == first)),
                        "the chests");
                event.setCancelled(refuse);
            });
            server.hold("chest", 5);
            server.mPlayer.setRotation(Vector3f(30, 0, 0));
            server.clickBlock(server.mPlayer, Vector3i(2, 99, 4));
            server.clickBlock(server.mPlayer, Vector3i(3, 99, 4));
            pair.atLeastOnce("the refused pair");
            same(server.world().containerSize({2, 100, 4}), (uint32_t) 27, "the slots after a refusal");
            refuse = false;
            require(server.world().breakBlock({3, 100, 4}, false), "the chest stayed");
            server.clickBlock(server.mPlayer, Vector3i(3, 99, 4));
            pair.atLeastOnce("the pair");
            same(server.world().containerSize({2, 100, 4}), (uint32_t) 54, "the slots of a pair");
        }

        void updates(Server &server) {
            bool refuse = true;
            bool torch = false;
            Watch<falcon::BlockUpdateEvent> update([&](falcon::BlockUpdateEvent &event) {
                require(isWorld(server, event.level()), "the level");
                if (event.position() == BlockPos(4, 101, 4)) {
                    torch = true;
                    event.setCancelled(refuse);
                }
            });
            server.setBlock(Vector3i(4, 100, 4), "stone");
            server.setBlock(Vector3i(4, 101, 4), "torch", R"({"torch_facing_direction":"top"})");
            server.setBlock(Vector3i(4, 100, 4), "air");
            require(torch && server.blockAt(Vector3i(4, 101, 4)) == "minecraft:torch",
                    "the torch after a refused update");
            refuse = false;
            torch = false;
            server.setBlock(Vector3i(4, 100, 4), "stone");
            server.setBlock(Vector3i(4, 100, 4), "air");
            server.tick(2);
            require(torch && server.blockAt(Vector3i(4, 101, 4)) == AIR, "the torch stands on nothing");
            update.atLeastOnce("the updates");
        }

        void farmland(Server &server) {
            server.setBlock(Vector3i(4, 99, 4), "farmland");
            server.mLevel.setBlockState(5, 99, 4, BlockState("minecraft:water"));
            bool refuse = true;
            Watch<falcon::FarmlandHydrationChangeEvent> hydration([&](falcon::FarmlandHydrationChangeEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 99, 4)
                                && event.previousMoisture() == 0 && event.moisture() == 7,
                        "the moisture");
                event.setMoisture(3);
                event.setCancelled(refuse);
            });
            const auto moisture = [&] {
                return server.mLevel.getBlockState(4, 99, 4).mStates.getInt("moisturized_amount", -1);
            };
            randomTick(server, Vector3i(4, 99, 4));
            same(moisture(), 0, "the moisture after a refusal");
            refuse = false;
            randomTick(server, Vector3i(4, 99, 4));
            hydration.expect(2, "the moistures");
            same(moisture(), 3, "the plugin's moisture");
        }

        void redstone(Server &server) {
            server.setBlock(Vector3i(4, 100, 4), "stone_button", R"({"facing_direction":1})");
            Watch<falcon::ButtonPushEvent> button([&](falcon::ButtonPushEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(4, 100, 4) && event.player()
                                && event.player()->name() == "Tester" && event.source()
                                && event.source()->handle() == server.player().entity().handle(),
                        "the button");
            });
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            button.expect(1, "the button");

            server.setBlock(Vector3i(6, 100, 4), "lever", R"({"lever_direction":"up_north_south"})");
            bool powered = false;
            Watch<falcon::LeverActionEvent> lever([&](falcon::LeverActionEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(6, 100, 4)
                                && event.player().name() == "Tester",
                        "the lever");
                powered = event.powered();
            });
            server.clickBlock(server.mPlayer, Vector3i(6, 100, 4));
            lever.expect(1, "the lever");
            require(powered, "the lever gives nothing");
            server.clickBlock(server.mPlayer, Vector3i(6, 100, 4));
            lever.expect(1, "the lever again");
            require(!powered, "the lever still gives");

            server.setBlock(Vector3i(7, 100, 4), "redstone_wire");
            int32_t forced = 7;
            Watch<falcon::RedstoneChangeEvent> wire([&](falcon::RedstoneChangeEvent &event) {
                if (event.position() != BlockPos(7, 100, 4))
                    return;
                require(isWorld(server, event.level()) && event.power() == 15 && event.previousPower() == 0,
                        "the power");
                event.setPower(forced);
            });
            server.clickBlock(server.mPlayer, Vector3i(6, 100, 4));
            server.tick(4);
            wire.atLeastOnce("the wire");
            same(server.mLevel.getBlockState(7, 100, 4).mStates.getInt("redstone_signal", -1), 7, "the plugin's power");
        }

        void plates(Server &server) {
            server.setBlock(Vector3i(2, 100, 2), "heavy_weighted_pressure_plate");
            bool refuse = true;
            std::string rewritten;
            Watch<falcon::PressurePlateUpdateEvent> plate([&](falcon::PressurePlateUpdateEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(2, 100, 2)
                                && event.strength() == 1 && (!rewritten.empty() || event.previousStrength() == 0)
                                && event.update().find("\"entities\":[7001]") != std::string::npos,
                        "the plate: " + event.update());
                if (!rewritten.empty())
                    event.setUpdate(rewritten);
                event.setCancelled(refuse);
            });
            const auto signal = [&] {
                return server.mLevel.getBlockState(2, 100, 2).mStates.getInt("redstone_signal", -1);
            };
            server.tick(2);
            plate.atLeastOnce("the refused plate");
            same(signal(), 0, "the plate after a refusal");
            refuse = false;
            rewritten =
                    R"({"block":{"identifier":"minecraft:heavy_weighted_pressure_plate","states":{"redstone_signal":9}},"entities":[]})";
            server.tick(2);
            plate.atLeastOnce("the plate");
            same(signal(), 9, "the plugin's plate");

            for (int32_t x = 8; x <= 10; ++x)
                server.setBlock(Vector3i(x, 100, 8), "trip_wire");
            bool powered = false;
            Watch<falcon::TripWireTripEvent> wire([&](falcon::TripWireTripEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(9, 100, 8), "the wire");
                powered = event.powered();
            });
            const falcon::Entity pig = server.spawn("pig", {9.5, 100, 8.5});
            DetectorSystem::tick(server.mOwner, server.mLevel);
            wire.atLeastOnce("the wire");
            require(powered, "the wire was not tripped");
            pig.teleport({20.5, 100, 20.5});
            const Vector3i at(9, 100, 8);
            DetectorSystem::onWireScheduled(server.mOwner, server.mLevel, at, server.mLevel.getBlockState(9, 100, 8));
            wire.atLeastOnce("the released wire");
            require(!powered, "the wire is still tripped");

            server.setBlock(Vector3i(12, 100, 12), "target");
            const falcon::Entity arrow = server.spawn("arrow", {12.5, 102, 12.5});
            Watch<falcon::TargetBlockHitEvent> target([&](falcon::TargetBlockHitEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(12, 100, 12)
                                && event.power() == 15 && event.previousPower() == 0
                                && event.projectile().handle() == arrow.handle(),
                        "the target");
                near(event.hit().y, 101, "where the target was hit");
            });
            DetectorSystem::onTargetHit(server.mOwner, server.mLevel, Vector3i(12, 100, 12),
                                        Vector3f(12.5f, 101, 12.5f), Vector3f(12.5f, 102, 12.5f),
                                        Server::actorOf(arrow), true);
            target.expect(1, "the target");
        }

        void pistons(Server &server) {
            server.setBlock(Vector3i(8, 100, 8), "sticky_piston", R"({"facing_direction":1})");
            server.setBlock(Vector3i(8, 101, 8), "stone");
            bool refuse = true;
            Watch<falcon::PistonExtendEvent> extend([&](falcon::PistonExtendEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(8, 100, 8) && event.face() == 1
                                && event.blocks() == std::vector<BlockPos>{BlockPos(8, 101, 8)},
                        "what the piston pushes");
                event.setCancelled(refuse);
            });
            const auto power = [&](bool on) {
                server.setBlock(Vector3i(9, 100, 8), on ? "redstone_block" : "air");
                server.tick(8);
            };
            power(true);
            extend.atLeastOnce("the refused push");
            same(server.blockAt(Vector3i(8, 101, 8)), std::string("minecraft:stone"), "the stone after a refusal");
            power(false);
            refuse = false;
            power(true);
            extend.atLeastOnce("the push");
            same(server.blockAt(Vector3i(8, 102, 8)), std::string("minecraft:stone"), "the pushed stone");
            refuse = true;
            Watch<falcon::PistonRetractEvent> retract([&](falcon::PistonRetractEvent &event) {
                require(isWorld(server, event.level()) && event.position() == BlockPos(8, 100, 8) && event.face() == 1
                                && event.blocks() == std::vector<BlockPos>{BlockPos(8, 102, 8)},
                        "what the piston pulls");
                event.setCancelled(refuse);
            });
            power(false);
            retract.atLeastOnce("the refused pull");
            same(server.blockAt(Vector3i(8, 102, 8)), std::string("minecraft:stone"), "the stone after a refused pull");
        }

        void fire(Server &server) {
            require(falcon::Server::setDifficulty(falcon::Difficulty::Hard), "the difficulty was refused");
            for (int32_t x = 7; x <= 9; ++x) {
                for (int32_t z = 7; z <= 9; ++z)
                    server.mLevel.setBlockState(x, 99, z, BlockState("minecraft:oak_planks"));
            }
            bool refuse = true;
            Watch<falcon::FireSpreadEvent> spread([&](falcon::FireSpreadEvent &event) {
                require(isWorld(server, event.level()) && event.source() == Vec3(8.5, 100.5, 8.5)
                                && std::abs(event.position().x - 8) <= 1,
                        "where the fire goes");
                event.setCancelled(refuse);
            });
            const auto fires = [&] {
                falcon::BlockFilter filter;
                filter.types = {"fire"};
                return server.world().blocks({7, 99, 7}, {9, 102, 9}, filter).size();
            };
            FireSystem::igniteFromLightning(server.mOwner, server.mLevel, Vector3i(8, 100, 8));
            spread.atLeastOnce("the refused fire");
            same(fires(), (size_t) 0, "the fires after a refusal");
            refuse = false;
            FireSystem::igniteFromLightning(server.mOwner, server.mLevel, Vector3i(8, 100, 8));
            spread.atLeastOnce("the fire");
            require(fires() > 0, "nothing burns");

            refuse = true;
            Watch<falcon::BlockBurnEvent> burn([&](falcon::BlockBurnEvent &event) {
                require(isWorld(server, event.level()) && event.blockName() == "minecraft:oak_planks"
                                && event.position().y == 99 && event.source() == Vec3(8.5, 100.5, 8.5),
                        "what burns");
                event.setCancelled(refuse);
            });
            const auto planks = [&] {
                falcon::BlockFilter filter;
                filter.types = {"oak_planks"};
                return server.world().blocks({7, 99, 7}, {9, 99, 9}, filter).size();
            };
            Watch<falcon::FireSpreadEvent> contain([](falcon::FireSpreadEvent &event) { event.cancel(); });
            const auto smoulder = [&] {
                server.world().fillBlocks({6, 100, 6}, {10, 102, 10}, "air");
                for (int attempt = 0; attempt < 2000 && burn.calls() == 0; ++attempt) {
                    server.mLevel.setBlockState(8, 100, 8, BlockState("minecraft:fire"));
                    FireSystem::onScheduledUpdate(server.mOwner, server.mLevel, Vector3i(8, 100, 8),
                                                  server.mLevel.getBlockState(8, 100, 8));
                }
            };
            smoulder();
            burn.atLeastOnce("the refused burning");
            same(planks(), (size_t) 9, "the planks after a refusal");
            refuse = false;
            smoulder();
            burn.atLeastOnce("the burning");
            same(planks(), (size_t) 8, "the burnt planks");
        }

        void portals(Server &server) {
            for (int32_t x = 10; x <= 13; ++x) {
                for (int32_t y = 100; y <= 104; ++y) {
                    if (x == 10 || x == 13 || y == 100 || y == 104)
                        server.setBlock(Vector3i(x, y, 12), "obsidian");
                }
            }
            bool refuse = true;
            Watch<falcon::PortalCreateEvent> portal([&](falcon::PortalCreateEvent &event) {
                const auto blocks = event.blocks();
                require(isWorld(server, event.level()) && blocks.size() == 6
                                && std::find(blocks.begin(), blocks.end(), BlockPos(11, 101, 12)) != blocks.end(),
                        "the portal");
                event.setCancelled(refuse);
            });
            require(!ObsidianBlock::tryLightPortal(server.mLevel, Vector3i(11, 101, 12), &server.mOwner),
                    "a refused portal lit");
            refuse = false;
            require(ObsidianBlock::tryLightPortal(server.mLevel, Vector3i(11, 101, 12), &server.mOwner)
                            && server.blockAt(Vector3i(11, 102, 12)) == "minecraft:portal",
                    "the portal did not light");
            portal.expect(2, "the portals");
        }

        void anchors(Server &server) {
            server.setBlock(Vector3i(4, 100, 4), "respawn_anchor", R"({"respawn_anchor_charge":2})");
            bool refuse = true;
            bool spawn = false;
            Watch<falcon::PlayerRespawnAnchorUseEvent> use([&](falcon::PlayerRespawnAnchorUseEvent &event) {
                require(isWorld(server, event.level()) && event.player().name() == "Tester"
                                && event.position() == BlockPos(4, 100, 4) && !event.setsSpawn(),
                        "the anchor");
                event.setSetsSpawn(spawn);
                event.setCancelled(refuse);
            });
            Watch<falcon::BlockPreExplodeEvent> blast([&](falcon::BlockPreExplodeEvent &event) {
                require(isWorld(server, event.level()) && event.player() && event.player()->name() == "Tester"
                                && event.position() == BlockPos(4, 100, 4) && event.radius() == 5,
                        "the blast");
                event.setRadius(2);
                event.setOptions(R"({"breaks":false,"fire":0})");
            });
            falcon::BlockPos point;
            falcon::Dimension dimension = falcon::Dimension::Overworld;
            server.player().clearSpawnPoint();
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            require(!server.player().spawnPoint(point, dimension), "a refused anchor was used");
            refuse = false;
            spawn = true;
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            require(server.player().spawnPoint(point, dimension) && point == BlockPos(4, 100, 4),
                    "the anchor set no spawn");
            blast.expect(0, "the blast of an anchor that set the spawn");
            spawn = false;
            server.setBlock(Vector3i(6, 100, 4), "dirt");
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            use.expect(3, "the anchors");
            blast.expect(1, "the blast");
            require(server.blockAt(Vector3i(4, 100, 4)) == AIR
                            && server.blockAt(Vector3i(6, 100, 4)) == "minecraft:dirt",
                    "a harmless blast broke blocks");

            Watch<falcon::BlockPreExplodeEvent> veto([](falcon::BlockPreExplodeEvent &event) { event.cancel(); });
            server.setBlock(Vector3i(4, 100, 4), "respawn_anchor", R"({"respawn_anchor_charge":2})");
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 4));
            same(server.blockAt(Vector3i(4, 100, 4)), std::string("minecraft:respawn_anchor"),
                 "the anchor of a refused blast");
        }
    }

    std::vector<Case> blockEventCases() {
        return {{"breaking", &breaking}, {"placing", &placing},
                {"growth", &growth},     {"leaves", &leaves},
                {"trees", &trees},       {"liquids", &liquids},
                {"corals", &corals},     {"eggs-and-chests", &eggsAndChests},
                {"updates", &updates},   {"farmland", &farmland},
                {"redstone", &redstone}, {"plates", &plates},
                {"pistons", &pistons},   {"fire", &fire},
                {"portals", &portals},   {"anchors", &anchors}};
    }
}

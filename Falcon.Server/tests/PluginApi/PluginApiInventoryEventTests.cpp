#include "PluginApiTestSupport.h"

#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/PlayerEnchantOptionsPacket.h"
#include "Protocol/Types/ContainerSlotType.h"
#include "Protocol/Types/ItemStackRequestAction.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemDurability.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/DispenserBlock.h"
#include "World/Level/Block/VanillaBlocks.h"

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Item;
        using Action = ItemStackRequestActionType;
        using Slot = ContainerSlotType;

        ItemStackRequestSlotData slot(Slot type, int index) {
            ItemStackRequestSlotData result;
            result.mContainer = type;
            result.mContainerName.mContainer = type;
            result.mSlot = index;
            return result;
        }

        ItemStackRequestAction move(Action type, Slot from, int fromSlot, Slot to, int toSlot, int count) {
            ItemStackRequestAction result;
            result.mType = type;
            result.mCount = count;
            result.mSource = slot(from, fromSlot);
            result.mDestination = slot(to, toSlot);
            return result;
        }

        ItemStackRequestAction consume(Slot from, int fromSlot, int count) {
            ItemStackRequestAction result;
            result.mType = Action::Consume;
            result.mCount = count;
            result.mSource = slot(from, fromSlot);
            return result;
        }

        void request(Server &server, std::vector<ItemStackRequestAction> actions) {
            ItemStackRequestPacket packet;
            packet.mRequests.emplace_back();
            packet.mRequests.front().mRequestId = -1;
            packet.mRequests.front().mActions = std::move(actions);
            InventoryHandler::handleItemStackRequest(server.mOwner, server.mPlayer.getNetworkIdentifier(),
                                                     server.mPlayer, packet);
        }

        std::string identifierOf(const ItemStack &stack) {
            return stack.isAir() ? "minecraft:air" : stack.mDefinition->getIdentifier();
        }

        void windows(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "chest");
            InventoryManager &manager = server.mPlayer.getInventoryManager();
            bool refuse = true;
            Watch<falcon::InventoryOpenEvent> open([&](falcon::InventoryOpenEvent &event) {
                require(event.player().name() == "Tester" && event.level().handle() == server.world().handle()
                                && event.position() == BlockPos(4, 100, 2) && event.blockName() == "minecraft:chest",
                        "what opens");
                event.setCancelled(refuse);
            });
            Watch<falcon::InventoryCloseEvent> close([&](falcon::InventoryCloseEvent &event) {
                require(event.player().name() == "Tester" && event.level().handle() == server.world().handle()
                                && event.position() == BlockPos(4, 100, 2) && event.blockName() == "minecraft:chest",
                        "what closes");
            });
            require(!manager.onClientOpenChest(Vector3i(4, 100, 2)) && !manager.isContainerOpen(),
                    "a refused chest opened");
            refuse = false;
            require(manager.onClientOpenChest(Vector3i(4, 100, 2)), "the chest did not open");
            open.expect(2, "the chests");

            server.player().inventory().setItem(0, *Item::create("diamond", 9));
            refuse = true;
            Watch<falcon::InventoryTransactionEvent> transaction([&](falcon::InventoryTransactionEvent &event) {
                require(event.player().name() == "Tester" && event.action() == "place"
                                && event.item().identifier() == "minecraft:diamond" && event.count() == 4
                                && event.sourceContainer() == "hotbar_and_inventory" && event.sourceSlot() == 0
                                && event.destinationContainer() == "container" && event.destinationSlot() == 5
                                && event.actions().empty(),
                        "the move: " + event.action() + " " + event.sourceContainer() + " "
                                + event.destinationContainer());
                event.setCancelled(refuse);
            });
            const auto place = [&] {
                request(server, {move(Action::Place, Slot::HotbarAndInventory, 0, Slot::LevelEntity, 5, 4)});
            };
            place();
            transaction.expect(1, "the refused move");
            require(!server.world().containerItem({4, 100, 2}, 5)
                            || server.world().containerItem({4, 100, 2}, 5)->isEmpty(),
                    "a refused move was made");
            refuse = false;
            place();
            transaction.expect(1, "the move");
            require(server.world().containerItem({4, 100, 2}, 5)->count() == 4
                            && server.player().inventory().item(0)->count() == 5,
                    "the diamonds did not move");
            std::string group;
            transaction.handle([&](falcon::InventoryTransactionEvent &event) {
                if (group.empty())
                    group = event.actions();
            });
            request(server, {move(Action::Take, Slot::HotbarAndInventory, 0, Slot::Cursor, 0, 2),
                             move(Action::Place, Slot::Cursor, 0, Slot::LevelEntity, 6, 2)});
            transaction.expect(2, "two moves in one");
            require(group.find("[\"take\",\"hotbar_and_inventory\",0,\"cursor\",0,2]") != std::string::npos
                            && group.find("[\"place\",\"cursor\",0,\"container\",6,2]") != std::string::npos,
                    "the group: " + group);
            manager.onCurrentWindowRemove();
            close.expect(1, "the close");
        }

        void crafting(Server &server) {
            require(falcon::Recipes::addShapeless("surface:gift", {"minecraft:stick"}, "minecraft:diamond", 2),
                    "the recipe was refused");
            int32_t recipe = 0;
            LoginHandler::buildCraftingData(server.mOwner);
            for (size_t index = 0; index < server.mOwner.getRecipeOutputs().size(); ++index) {
                const ItemStack &output = server.mOwner.getRecipeOutputs()[index];
                if (identifierOf(output) == "minecraft:diamond" && output.mCount == 2)
                    recipe = (int32_t) index + 1;
            }
            require(recipe != 0, "the recipe is not in the book");
            server.mPlayer.getInventory().setCraftingItem(0, server.mOwner.createItemStack("minecraft:stick", 3));
            bool refuse = true;
            Watch<falcon::CraftItemEvent> craft([&](falcon::CraftItemEvent &event) {
                require(event.player().name() == "Tester" && event.result().identifier() == "minecraft:diamond"
                                && event.times() == 1 && event.recipeId() == recipe && event.inputs().size() == 1
                                && event.inputs()[0].identifier() == "minecraft:stick" && event.grid().front() == '[',
                        "the craft");
                event.setCancelled(refuse);
            });
            ItemStackRequestAction start;
            start.mType = Action::CraftRecipe;
            start.mRecipeNetworkId = recipe;
            start.mNumberOfRequestedCrafts = 1;
            const auto make = [&] {
                request(server, {start, consume(Slot::CraftingInput, PlayerInventory::CRAFTING_NETWORK_SLOT_FIRST, 1),
                                 move(Action::Place, Slot::CreatedOutput, 50, Slot::HotbarAndInventory, 3, 2)});
            };
            make();
            craft.expect(1, "the refused craft");
            same(server.mPlayer.getInventory().getCraftingItem(0).mCount, 3, "the sticks after a refusal");
            refuse = false;
            make();
            craft.expect(1, "the craft");
            require(server.player().inventory().item(3)->count() == 2
                            && server.mPlayer.getInventory().getCraftingItem(0).mCount == 2,
                    "nothing was made");
        }

        void enchanting(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "enchanting_table");
            server.player().setXpLevel(30);
            InventoryManager &manager = server.mPlayer.getInventoryManager();
            PlayerInventory &inventory = server.mPlayer.getInventory();
            server.player().inventory().setItem(0, *Item::create("diamond_sword"));
            *inventory.resolveSlot(Slot::EnchantingMaterial,
                                   0) = server.mOwner.createItemStack("minecraft:lapis_lazuli", 3);
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            require(manager.isContainerOpen(), "the table did not open");
            bool rewrite = true;
            Watch<falcon::PlayerEnchantingOptionsEvent> options([&](falcon::PlayerEnchantingOptionsEvent &event) {
                require(event.player().name() == "Tester" && event.level().handle() == server.world().handle()
                                && event.position() == BlockPos(4, 100, 2),
                        "the table");
                if (event.input().identifier() != "minecraft:diamond_sword")
                    return;
                require(event.material().identifier() == "minecraft:lapis_lazuli" && event.options().size() > 2,
                        "the options: " + event.options());
                // one option of sharpness 3 for 3 levels, without a name
                if (rewrite)
                    event.setOptions(R"([[3,"",[[9,3]]]])");
                else
                    event.cancel();
            });
            request(server, {move(Action::Place, Slot::HotbarAndInventory, 0, Slot::EnchantingInput, 14, 1)});
            options.atLeastOnce("the options");
            auto sent = server.sent<PlayerEnchantOptionsPacket>();
            require(sent.mOptions.size() == 1 && sent.mOptions[0].mCost == 3 && sent.mOptions[0].mEnchants0.size() == 1
                            && sent.mOptions[0].mEnchants0[0].mType == 9 && sent.mOptions[0].mEnchants0[0].mLevel == 3,
                    "the plugin's option was not offered");

            bool refuse = true;
            Watch<falcon::ItemEnchantEvent> enchant([&](falcon::ItemEnchantEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:diamond_sword"
                                && event.item().enchantmentLevel(9) == 0 && event.result().enchantmentLevel(9) == 3
                                && event.levelCost() == 1 && event.requiredLevel() == 3,
                        "the enchantment: " + std::to_string(event.levelCost()) + " "
                                + std::to_string(event.requiredLevel()));
                Item better = event.result();
                better.setCustomName("Blessed");
                event.setResult(better);
                event.setCancelled(refuse);
            });
            ItemStackRequestAction start;
            start.mType = Action::CraftRecipe;
            start.mRecipeNetworkId = sent.mOptions[0].mEnchantNetId;
            start.mNumberOfRequestedCrafts = 1;
            const auto buy = [&] {
                request(server, {start, consume(Slot::EnchantingInput, 14, 1), consume(Slot::EnchantingMaterial, 15, 1),
                                 move(Action::Place, Slot::CreatedOutput, 50, Slot::EnchantingInput, 14, 1)});
            };
            buy();
            enchant.expect(1, "the refused enchantment");
            same(server.player().xpLevel(), 30, "the levels after a refusal");
            refuse = false;
            buy();
            enchant.expect(1, "the enchantment");
            const ItemStack &made = *inventory.resolveSlot(Slot::EnchantingInput, 0);
            require(server.player().xpLevel() == 29 && made.mTag.isCompound() && made.mTag.get("display") != nullptr
                            && made.mTag.get("display")->getString("Name") == "Blessed",
                    "the sword is not the plugin's");
        }

        void anvils(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "anvil");
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            require(server.mPlayer.getInventoryManager().isAnvilOpen(), "the anvil did not open");
            PlayerInventory &inventory = server.mPlayer.getInventory();
            ItemStack sword = server.mOwner.createItemStack("minecraft:diamond_sword", 1);
            sword.mDamage = 1000;
            inventory.setAnvilItem(0, sword);
            inventory.setAnvilItem(1, server.mOwner.createItemStack("minecraft:diamond", 2));
            server.player().setXpLevel(8);
            Watch<falcon::AnvilUseEvent> use([&](falcon::AnvilUseEvent &event) {
                require(event.player().name() == "Tester" && event.anvil() == BlockPos(4, 100, 2)
                                && event.levels() == 2,
                        "the anvil");
                event.setLevels(5);
            });
            ItemStackRequestAction start;
            start.mType = Action::CraftRecipeOptional;
            start.mFilteredStringIndex = -1;
            request(server, {start, consume(Slot::AnvilInput, 1, 1), consume(Slot::AnvilMaterial, 2, 2),
                             move(Action::Take, Slot::CreatedOutput, 50, Slot::Inventory, 0, 1)});
            use.expect(1, "the repair");
            require(server.player().xpLevel() == 3 && identifierOf(inventory.getItem(0)) == "minecraft:diamond_sword",
                    "the plugin's price was not paid");
        }

        void furnaces(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "furnace");
            require(server.world().setContainerItem({4, 100, 2}, 0, *Item::create("raw_iron", 5))
                            && server.world().setContainerItem({4, 100, 2}, 1, *Item::create("coal", 5)),
                    "the furnace took nothing");
            bool refuse = true;
            Watch<falcon::FurnaceBurnEvent> burn([&](falcon::FurnaceBurnEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 100, 2)
                                && event.fuel().identifier() == "minecraft:coal" && event.burnTime() == 1600,
                        "the fuel");
                event.setBurnTime(250);
                event.setCancelled(refuse);
            });
            server.tick();
            burn.atLeastOnce("the refused fuel");
            same(server.world().containerItem({4, 100, 2}, 1)->count(), (uint32_t) 5, "the coal after a refusal");
            refuse = false;
            server.tick();
            burn.expect(1, "the fuel");
            same(server.world().containerItem({4, 100, 2}, 1)->count(), (uint32_t) 4, "the burnt coal");

            bool refuseSmelt = true;
            Watch<falcon::FurnaceSmeltEvent> smelt([&](falcon::FurnaceSmeltEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 100, 2)
                                && event.source().identifier() == "minecraft:raw_iron"
                                && event.result().identifier() == "minecraft:iron_ingot",
                        "what melts");
                event.setResult(*Item::create("gold_ingot", 2));
                event.setCancelled(refuseSmelt);
            });
            for (int tick = 0; tick < 240 && smelt.calls() == 0; ++tick)
                server.tick();
            smelt.atLeastOnce("the refused smelt");
            require(!server.world().containerItem({4, 100, 2}, 2)
                            || server.world().containerItem({4, 100, 2}, 2)->isEmpty(),
                    "a refused smelt gave something");
            refuseSmelt = false;
            burn.handle(nullptr);
            for (int tick = 0; tick < 600 && smelt.calls() == 0; ++tick)
                server.tick();
            smelt.expect(1, "the smelt");
            const auto made = server.world().containerItem({4, 100, 2}, 2);
            require(made && made->identifier() == "minecraft:gold_ingot" && made->count() == 2,
                    "the result is not the plugin's");
        }

        void brewing(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "brewing_stand");
            auto &stand = server.mLevel.getBlockActors().getOrCreate<BrewingStandBlockActor>(Vector3i(4, 100, 2));
            const auto set = [&](int index, const char *identifier, int count) {
                stand.getInventory().setContainerItem(index, server.mOwner.createItemStack(identifier, count));
            };
            set(BrewingStandBlockActor::SLOT_INGREDIENT, "minecraft:nether_wart", 3);
            set(BrewingStandBlockActor::SLOT_FUEL, "minecraft:blaze_powder", 2);
            set(1, "minecraft:potion", 1);
            set(2, "minecraft:potion", 1);
            const auto ticks = [&](int count) {
                for (int tick = 0; tick < count; ++tick)
                    stand.tick(server.mOwner);
            };
            bool refuse = true;
            Watch<falcon::BrewingFuelUseEvent> fuel([&](falcon::BrewingFuelUseEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 100, 2)
                                && event.fuel().identifier() == "minecraft:blaze_powder" && event.fuelTime() == 20,
                        "the fuel");
                event.setFuelTime(5);
                event.setCancelled(refuse);
            });
            ticks(1);
            fuel.atLeastOnce("the refused fuel");
            same(stand.getInventory().getContainerItem(BrewingStandBlockActor::SLOT_FUEL).mCount, 2,
                 "the powder after a refusal");
            refuse = false;
            ticks(1);
            fuel.expect(1, "the fuel");
            same((int) stand.saveNbt().getShort("FuelAmount"), 5, "the plugin's fuel");

            bool refuseBrew = true;
            Watch<falcon::BrewEvent> brew([&](falcon::BrewEvent &event) {
                require(event.level().handle() == server.world().handle() && event.block() == BlockPos(4, 100, 2)
                                && event.ingredient().identifier() == "minecraft:nether_wart",
                        "the brew");
                event.setCancelled(refuseBrew);
            });
            Watch<falcon::BrewItemEvent> item([&](falcon::BrewItemEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 100, 2)
                                && event.input().identifier() == "minecraft:potion" && event.input().damage() == 0
                                && event.result().damage() == 4 && (event.slot() == 1 || event.slot() == 2),
                        "the potion");
                if (event.slot() == 1)
                    event.setResult(*Item::create("honey_bottle"));
                else
                    event.cancel();
            });
            for (int tick = 0; tick < 500 && brew.calls() == 0; ++tick)
                ticks(1);
            brew.atLeastOnce("the refused brew");
            item.expect(0, "the potions of a refused brew");
            refuseBrew = false;
            for (int tick = 0; tick < 500 && brew.calls() == 0; ++tick)
                ticks(1);
            brew.expect(1, "the brew");
            item.expect(2, "the potions");
            require(identifierOf(stand.getInventory().getContainerItem(1)) == "minecraft:honey_bottle"
                            && stand.getInventory().getContainerItem(2).mDamage == 0,
                    "the potions are not the plugin's");
        }

        void campfires(Server &server) {
            server.setBlock(Vector3i(4, 100, 2), "campfire");
            auto &fire = server.mLevel.getBlockActors().getOrCreate<CampfireBlockActor>(Vector3i(4, 100, 2));
            ItemStack beef = server.mOwner.createItemStack("beef", 1);
            require(fire.addFood(beef), "the campfire took nothing");
            bool refuse = true;
            Watch<falcon::CampfireCookEvent> cook([&](falcon::CampfireCookEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 100, 2)
                                && event.slot() == 0 && event.input().identifier() == "minecraft:beef"
                                && event.result().identifier() == "minecraft:cooked_beef",
                        "what cooks");
                event.setResult(*Item::create("diamond", 2));
                event.setCancelled(refuse);
            });
            const auto bake = [&] {
                for (int tick = 0; tick < 700 && cook.calls() == 0; ++tick)
                    fire.tick(server.mOwner);
            };
            bake();
            cook.expect(1, "the refused beef");
            require(server.mOwner.getItemEntities().empty(), "a refused beef fell out");
            refuse = false;
            bake();
            cook.expect(1, "the beef");
            require(server.mOwner.getItemEntities().size() == 1
                            && identifierOf(server.mOwner.getItemEntities()[0]->getItem()) == "minecraft:diamond",
                    "what fell out is not the plugin's");
        }

        void hoppersAndDispensers(Server &server) {
            server.setBlock(Vector3i(6, 102, 6), "chest");
            server.setBlock(Vector3i(6, 101, 6), "hopper", R"({"facing_direction":0})");
            server.setBlock(Vector3i(6, 100, 6), "chest");
            require(server.world().setContainerItem({6, 102, 6}, 0, *Item::create("diamond", 1)),
                    "the chest took nothing");
            bool refuse = true;
            bool pushed = false;
            bool pulled = false;
            Watch<falcon::HopperTransferEvent> transfer([&](falcon::HopperTransferEvent &event) {
                require(event.level().handle() == server.world().handle() && event.hopper() == BlockPos(6, 101, 6)
                                && event.item().identifier() == "minecraft:diamond" && event.item().count() == 1,
                        "what moves");
                (event.pushing() ? pushed : pulled) = true;
                event.setCancelled(refuse);
            });
            server.tick(20);
            transfer.atLeastOnce("the refused diamond");
            require(pulled && !pushed && server.world().containerItem({6, 102, 6}, 0)->count() == 1,
                    "a refused diamond moved");
            refuse = false;
            server.tick(40);
            transfer.atLeastOnce("the diamond");
            bool arrived = false;
            for (uint32_t index = 0; index < 27; ++index) {
                const auto item = server.world().containerItem({6, 100, 6}, index);
                arrived = arrived || (item && item->identifier() == "minecraft:diamond");
            }
            require(pushed && arrived, "the diamond did not arrive");

            server.setBlock(Vector3i(10, 100, 6), "dropper", R"({"facing_direction":1})");
            require(server.world().setContainerItem({10, 100, 6}, 0, *Item::create("emerald", 2)),
                    "the dropper took nothing");
            refuse = true;
            Watch<falcon::BlockDispenseEvent> dispense([&](falcon::BlockDispenseEvent &event) {
                require(event.level().handle() == server.world().handle() && event.block() == BlockPos(10, 100, 6)
                                && event.blockName() == "minecraft:dropper"
                                && event.item().identifier() == "minecraft:emerald",
                        "what is thrown out");
                event.setCancelled(refuse);
            });
            const auto pulse = [&] {
                server.setBlock(Vector3i(11, 100, 6), "redstone_block");
                server.tick(8);
                server.setBlock(Vector3i(11, 100, 6), "air");
                server.tick(8);
            };
            pulse();
            dispense.expect(1, "the refused emerald");
            same(server.world().containerItem({10, 100, 6}, 0)->count(), (uint32_t) 2, "the emeralds after a refusal");
            refuse = false;
            pulse();
            dispense.expect(1, "the emerald");
            same(server.world().containerItem({10, 100, 6}, 0)->count(), (uint32_t) 1, "the emeralds left");
        }

        void droppedItems(Server &server) {
            const Item diamonds = *Item::create("diamond", 3);
            bool refuse = true;
            Watch<falcon::ItemSpawnEvent> spawn([&](falcon::ItemSpawnEvent &event) {
                require(event.level().handle() == server.world().handle()
                                && event.item().identifier() == "minecraft:diamond" && event.item().count() == 3
                                && event.position() == falcon::Vec3(9.5, 100.5, 9.5),
                        "what drops");
                // the live stack
                event.item().setCount(2);
                event.setCancelled(refuse);
            });
            require(!server.world().spawnItem({9.5, 100.5, 9.5}, diamonds, {0, 0, 0}, 0), "a refused drop lies there");
            refuse = false;
            const auto dropped = server.world().spawnItem({9.5, 100.5, 9.5}, diamonds, {0, 0, 0}, 0);
            require(dropped && dropped->droppedItem()->count() == 2, "the plugin did not change the stack");
            spawn.expect(2, "the drops");
            spawn.handle(nullptr);

            refuse = true;
            Watch<falcon::ItemDespawnEvent> despawn([&](falcon::ItemDespawnEvent &event) {
                require(event.item().handle() == dropped->handle(), "what disappears");
                event.setCancelled(refuse);
            });
            auto &actor = static_cast<ItemActor &>(Server::actorOf(*dropped));
            actor.setAge(100000);
            ItemActorHandler::tickItemActors(server.mOwner);
            despawn.expect(1, "the refused end");
            require(!actor.isRemoved() && actor.getAge() < 10, "a refused end was the end");
            refuse = false;

            const auto other = server.world().spawnItem({9.5, 100.5, 9.6}, *Item::create("diamond", 1), {0, 0, 0}, 0);
            require(other.has_value(), "no second drop");
            bool refuseMerge = true;
            Watch<falcon::ItemMergeEvent> merge([&](falcon::ItemMergeEvent &event) {
                require(event.item().handle() == other->handle() && event.into()
                                && event.into()->handle() == dropped->handle(),
                        "what joins what");
                event.setCancelled(refuseMerge);
            });
            const auto settle = [&] {
                for (int tick = 0; tick < 80 && merge.calls() == 0; ++tick)
                    server.tick();
            };
            settle();
            merge.atLeastOnce("the refused merge");
            same(dropped->droppedItem()->count(), (uint32_t) 2, "the stack after a refusal");
            refuseMerge = false;
            settle();
            merge.expect(1, "the merge");
            same(dropped->droppedItem()->count(), (uint32_t) 3, "the joined stack");

            bool refusePickup = true;
            Watch<falcon::PlayerPickupItemEvent> pickup([&](falcon::PlayerPickupItemEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:diamond"
                                && event.item().count() == 3,
                        "what is picked up");
                event.setCancelled(refusePickup);
            });
            Watch<falcon::EntityItemPickupAfterEvent> picked([&](falcon::EntityItemPickupAfterEvent &event) {
                require(event.player().name() == "Tester" && event.itemId() == "minecraft:diamond"
                                && event.count() == 3,
                        "what was picked up");
            });
            server.mPlayer.setPosition(Vector3f(9.5f, 100, 9.5f));
            dropped->setPickupDelay(0);
            ItemActorHandler::tickItemActors(server.mOwner);
            pickup.atLeastOnce("the refused pickup");
            picked.expect(0, "what nobody picked up");
            refusePickup = false;
            ItemActorHandler::tickItemActors(server.mOwner);
            pickup.expect(1, "the pickup");
            picked.expect(1, "what was picked up");
            same(server.player().inventory().item(0)->count(), (uint32_t) 3, "the diamonds picked up");
        }

        void heldItems(Server &server) {
            const falcon::PlayerInventory inventory = server.player().inventory();
            inventory.setItem(2, *Item::create("stone", 7));
            bool refuse = true;
            Watch<falcon::PlayerItemHeldEvent> held([&](falcon::PlayerItemHeldEvent &event) {
                require(event.player().name() == "Tester" && event.previousSlot() == 0 && event.newSlot() == 2
                                && event.item().identifier() == "minecraft:stone",
                        "the slots");
                event.setCancelled(refuse);
            });
            Watch<falcon::PlayerHotbarSlotChangeEvent> changed([&](falcon::PlayerHotbarSlotChangeEvent &event) {
                require(event.player().name() == "Tester" && event.previousSlot() == 0 && event.slot() == 2
                                && event.itemId() == "minecraft:stone",
                        "the slots after");
            });
            inventory.setSelectedSlot(2);
            changed.expect(0, "a slot nobody chose");
            same(inventory.selectedSlot(), (uint32_t) 0, "the slot after a refusal");
            refuse = false;
            inventory.setSelectedSlot(2);
            held.expect(2, "the slots");
            changed.expect(1, "the slot chosen");

            refuse = true;
            Watch<falcon::PlayerDropItemEvent> drop([&](falcon::PlayerDropItemEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:stone"
                                && event.item().count() == 3,
                        "what is thrown");
                event.setCancelled(refuse);
            });
            ItemStackRequestAction throwAway;
            throwAway.mType = Action::Drop;
            throwAway.mCount = 3;
            throwAway.mSource = slot(Slot::HotbarAndInventory, 2);
            request(server, {throwAway});
            drop.expect(1, "the refused throw");
            require(inventory.item(2)->count() == 7 && server.mOwner.getItemEntities().empty(),
                    "a refused throw was made");
            refuse = false;
            request(server, {throwAway});
            drop.expect(1, "the throw");
            require(inventory.item(2)->count() == 4 && server.mOwner.getItemEntities().size() == 1,
                    "nothing was thrown");

            Watch<falcon::PlayerArmorChangeEvent> armor([&](falcon::PlayerArmorChangeEvent &event) {
                require(event.player().name() == "Tester" && event.slot() == falcon::ArmorSlot::Legs
                                && event.item().identifier() == "minecraft:iron_leggings"
                                && event.previousItem().isEmpty(),
                        "the armour");
            });
            inventory.setArmor(falcon::ArmorSlot::Legs, *Item::create("iron_leggings"));
            armor.expect(1, "the armour");
        }

        void wear(Server &server) {
            ItemStack sword = server.mOwner.createItemStack("minecraft:iron_sword", 1);
            bool refuse = true;
            Watch<falcon::ItemDamageEvent> damage([&](falcon::ItemDamageEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:iron_sword"
                                && event.damage() == 2,
                        "the wear");
                event.setDamage(300);
                event.setCancelled(refuse);
            });
            Watch<falcon::ItemBreakEvent> broken([&](falcon::ItemBreakEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:iron_sword",
                        "what broke");
            });
            ItemDurability::apply(&server.mPlayer, sword, 2);
            require(sword.mDamage == 0, "a refused wear was made");
            broken.expect(0, "a sword that holds");
            refuse = false;
            ItemDurability::apply(&server.mPlayer, sword, 2);
            damage.expect(2, "the wears");
            broken.expect(1, "the broken sword");
            require(sword.isAir(), "the sword holds");
        }

        void itemUse(Server &server) {
            server.hold("apple", 5);
            server.mPlayer.setFood(10);
            bool refuse = true;
            Watch<falcon::PlayerItemUseEvent> use([&](falcon::PlayerItemUseEvent &event) {
                require(event.player().name() == "Tester" && !event.item().isEmpty(), "what is used");
                event.setCancelled(refuse);
            });
            Watch<falcon::PlayerItemStartUseEvent> start([&](falcon::PlayerItemStartUseEvent &event) {
                require(event.player().name() == "Tester" && event.itemId() == "minecraft:apple"
                                && event.useDuration() == 32,
                        "the meal");
            });
            Watch<falcon::PlayerItemCompleteUseEvent> complete([&](falcon::PlayerItemCompleteUseEvent &event) {
                require(event.player().name() == "Tester" && event.itemId() == "minecraft:apple"
                                && event.useDuration() == 32,
                        "the end of the meal");
            });
            bool refuseMeal = true;
            Watch<falcon::PlayerItemConsumeEvent> consumeWatch([&](falcon::PlayerItemConsumeEvent &event) {
                require(event.player().name() == "Tester" && event.item().identifier() == "minecraft:apple",
                        "what is eaten");
                event.setCancelled(refuseMeal);
            });
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            use.expect(1, "the refused use");
            start.expect(0, "a meal nobody started");
            refuse = false;
            const auto eat = [&] {
                ServerTickProbe::useItem(server.mOwner, server.mPlayer);
                for (int tick = 0; tick < 50; ++tick)
                    ServerTickProbe::advanceItemUse(server.mOwner, server.mPlayer, 1);
            };
            eat();
            start.expect(1, "the meal");
            consumeWatch.expect(1, "the refused apple");
            require(server.player().food() == 10 && server.player().inventory().heldItem()->count() == 5,
                    "a refused apple was eaten");
            complete.expect(0, "the end of a refused meal");
            refuseMeal = false;
            eat();
            consumeWatch.expect(1, "the apple");
            complete.expect(1, "the end of the meal");
            require(server.player().food() == 14 && server.player().inventory().heldItem()->count() == 4,
                    "the apple was not eaten");

            server.hold("snowball", 2);
            Watch<falcon::PlayerItemUseAfterEvent> used([&](falcon::PlayerItemUseAfterEvent &event) {
                require(event.player().name() == "Tester" && event.itemId() == "minecraft:snowball", "what was used");
            });
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            used.expect(1, "the snowball");
        }

        void buckets(Server &server) {
            server.mLevel.setBlockState(4, 99, 2, BlockState("minecraft:water"));
            server.hold("bucket");
            server.mPlayer.setRotation(Vector3f(48, -90, 0));
            bool refuse = true;
            Watch<falcon::PlayerBucketFillEvent> fill([&](falcon::PlayerBucketFillEvent &event) {
                require(event.player().name() == "Tester" && event.bucket().identifier() == "minecraft:bucket"
                                && event.block() == BlockPos(4, 99, 2) && event.blockName() == "minecraft:water",
                        "what fills the bucket");
                event.setCancelled(refuse);
            });
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            fill.expect(1, "the refused water");
            same(server.blockAt(Vector3i(4, 99, 2)), std::string("minecraft:water"), "the water after a refusal");
            refuse = false;
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            fill.expect(1, "the water");
            require(server.blockAt(Vector3i(4, 99, 2)) == "minecraft:air"
                            && server.player().inventory().heldItem()->identifier() == "minecraft:water_bucket",
                    "the bucket is empty");

            refuse = true;
            Watch<falcon::PlayerBucketEmptyEvent> empty([&](falcon::PlayerBucketEmptyEvent &event) {
                require(event.player().name() == "Tester" && event.bucket().identifier() == "minecraft:water_bucket"
                                && event.block() == BlockPos(5, 100, 2) && event.blockName() == "minecraft:air",
                        "where the water goes");
                event.setCancelled(refuse);
            });
            server.clickBlock(server.mPlayer, Vector3i(5, 99, 2));
            empty.expect(1, "the refused pour");
            same(server.blockAt(Vector3i(5, 100, 2)), std::string("minecraft:air"), "the ground after a refusal");
            refuse = false;
            server.clickBlock(server.mPlayer, Vector3i(5, 99, 2));
            empty.expect(1, "the pour");
            require(server.blockAt(Vector3i(5, 100, 2)).find("water") != std::string::npos, "nothing was poured");
        }
    }

    std::vector<Case> inventoryEventCases() {
        return {{"windows", &windows},
                {"crafting", &crafting},
                {"enchanting", &enchanting},
                {"anvils", &anvils},
                {"furnaces", &furnaces},
                {"brewing", &brewing},
                {"campfires", &campfires},
                {"hoppers-and-dispensers", &hoppersAndDispensers},
                {"dropped-items", &droppedItems},
                {"held-items", &heldItems},
                {"wear", &wear},
                {"item-use", &itemUse},
                {"buckets", &buckets}};
    }
}

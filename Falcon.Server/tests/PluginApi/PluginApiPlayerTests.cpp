#include "PluginApiTestSupport.h"

#include "Network/Handler/ChunkStreamHandler.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/ModalFormRequestPacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/TransferPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerOpenPacket.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/ShownBlocks.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::Item;
        using falcon::Player;

        uint32_t id(MinecraftPacketIds packet) {
            return (uint32_t) packet;
        }

        void identity(Server &server) {
            const Player player = server.player();
            server.mPlayer.setXuid("2535400000000001");
            server.mPlayer.setUuid("01234567-89ab-cdef-0123-456789abcdef");
            server.mPlayer.setLocale("fr_FR");
            server.mPlayer.setBuildPlatform(7);
            same(player.name(), std::string("Tester"), "the name");
            same(player.xuid(), std::string("2535400000000001"), "the xuid");
            same(player.uuid(), std::string("01234567-89ab-cdef-0123-456789abcdef"), "the uuid");
            same(player.address(), server.mPlayer.getAddress(), "the address");
            same(player.language(), std::string("fr_FR"), "the language");
            same(player.deviceOs(), 7, "the device");
            same(player.uniqueId(), server.mPlayer.getUniqueId(), "the unique id");
            require(player.protocolVersion() > 0, "the player has no protocol version");
            same(player.ping(), -1, "the ping of a connection never measured");

            const auto online = falcon::Server::onlinePlayers();
            require(online.size() == 1 && online[0].handle() == player.handle(), "the player is not online");
            require(falcon::Server::findPlayer("Tester")->handle() == player.handle(), "the player is not found");
            require(!falcon::Server::findPlayer("Nobody"), "somebody else is found");

            require(!player.isOperator(), "the player starts as an operator");
            player.setOperator(true);
            require(player.isOperator(), "the player is no operator");
            player.setOperator(false);
            require(!player.isOperator(), "the player stayed an operator");

            require(player.hasChunk(0, 0) && !player.hasChunk(50, 50), "the chunks the client holds");
            server.mPlayer.getChunkStreamState().mRadius = 3;
            same(player.viewDistance(), 3, "the view distance");
        }

        void modes(Server &server) {
            const Player player = server.player();
            using falcon::GameMode;
            for (const GameMode mode:
                 {GameMode::Creative, GameMode::Adventure, GameMode::Spectator, GameMode::Survival}) {
                player.setGameMode(mode);
                require(player.gameMode() == mode, "game mode " + std::to_string((int) mode) + " did not stay");
            }
            player.setGameMode((GameMode) 42);
            require(player.gameMode() == GameMode::Survival, "an unknown game mode was taken");

            require(!player.allowFlight() && !player.isFlying(), "a survival player flies");
            player.setAllowFlight(true);
            require(player.allowFlight(), "flight was not allowed");
            player.setFlying(true);
            require(player.isFlying(), "the player does not fly");
            player.setFlying(false);
            require(!player.isFlying(), "the player still flies");
            player.setAllowFlight(false);
            require(!player.allowFlight(), "flight is still allowed");

            near(player.flySpeed(), 0.05, "the flying speed");
            require(player.setFlySpeed(0.2f), "the flying speed was refused");
            near(player.flySpeed(), 0.2, "the new flying speed");
            require(!player.setFlySpeed(0) && !player.setFlySpeed(-1) && !player.setFlySpeed(std::nanf("")),
                    "a bad flying speed was taken");

            near(player.scale(), 1, "the scale");
            require(player.setScale(2) && !player.setScale(0) && !player.setScale(std::nanf("")), "the scales taken");
            near(player.scale(), 2, "the new scale");
            near(player.entity().height(), 3.6, "the height at twice the size");
        }

        void hungerAndExperience(Server &server) {
            const Player player = server.player();
            player.setFood(12);
            near(player.food(), 12, "the food");
            player.setFood(500);
            near(player.food(), 20, "food past the maximum");
            player.setFood(-3);
            near(player.food(), 0, "food below zero");
            player.setFood(std::nanf(""));
            near(player.food(), 0, "food that is no number");
            server.mPlayer.setSaturation(3.5f);
            server.mPlayer.setExhaustion(2.25f);
            near(player.saturation(), 3.5, "the saturation");
            near(player.exhaustion(), 2.25, "the exhaustion");

            player.setXpLevel(5);
            same(player.xpLevel(), 5, "the level");
            player.setXpLevel(-2);
            same(player.xpLevel(), 0, "a level below zero");
            same(player.totalXp(), 0, "no experience");
            // level 0 takes 7 points
            same(player.xpForNextLevel(), 7, "what level 0 takes");
            same(player.addXp(10), 10, "the total after 10 points");
            same(player.xpLevel(), 1, "the level after 10 points");
            same(player.xpAtLevel(), 3, "the points of level 1");
            same(player.totalXp(), 10, "the total");
            same(player.addLevels(4), 5, "the level after 4 more");
            const auto shown = server.sent<UpdateAttributesPacket>().mAttributes;
            require(std::any_of(shown.begin(), shown.end(),
                                [](const AttributeData &one) {
                                    return one.mName == "minecraft:player.level" && one.mValue == 5;
                                }),
                    "the client was not told its level");
            same(player.addLevels(-100), 0, "the level after losing them all");
        }

        void inventory(Server &server) {
            const falcon::PlayerInventory inventory = server.player().inventory();
            const Item stone = *Item::create("stone", 5);
            same(inventory.size(), (uint32_t) 36, "the size");
            inventory.setItem(7, stone);
            require(inventory.item(7)->identifier() == "minecraft:stone" && inventory.item(7)->count() == 5,
                    "the slot did not take the stone");
            require(server.mPlayer.getInventory().getItem(7).mCount == 5, "the player does not hold the stone");
            require(!inventory.item(36), "a slot past the end");
            inventory.setItem(36, stone);
            inventory.setSelectedSlot(7);
            same(inventory.selectedSlot(), (uint32_t) 7, "the selected slot");
            inventory.setSelectedSlot(9);
            same(inventory.selectedSlot(), (uint32_t) 7, "a slot outside the hotbar");
            require(inventory.heldItem() && inventory.heldItem()->count() == 5, "the held item");
            inventory.setItem(7, *Item::create("stone", 1));
            inventory.item(7)->setCount(64);
            same(inventory.item(7)->count(), (uint32_t) 1, "a read stack is a copy");

            require(inventory.give(*Item::create("stone", 63)), "the stone was not given");
            same(inventory.item(7)->count(), (uint32_t) 64, "the stack filled up");
            for (uint32_t slot = 0; slot < 36; ++slot)
                inventory.setItem(slot, *Item::create("dirt", 64));
            require(!inventory.give(stone), "a full inventory took the stone");

            using falcon::ArmorSlot;
            const char *const pieces[] = {"iron_helmet", "iron_chestplate", "iron_leggings", "iron_boots"};
            for (uint32_t slot = 0; slot < 4; ++slot) {
                inventory.setArmor((ArmorSlot) slot, *Item::create(pieces[slot]));
                same(inventory.armor((ArmorSlot) slot)->identifier(), "minecraft:" + std::string(pieces[slot]),
                     "the armour worn");
            }
            require(!inventory.armor((ArmorSlot) 4), "a fifth piece of armour");
            inventory.setOffhand(*Item::create("shield"));
            same(inventory.offhand()->identifier(), std::string("minecraft:shield"), "the off hand");

            same(inventory.enderChestSize(), (uint32_t) 27, "the ender chest");
            require(inventory.setEnderChestItem(26, stone) && !inventory.setEnderChestItem(27, stone),
                    "the slots of the ender chest");
            same(inventory.enderChestItem(26)->count(), (uint32_t) 5, "the stone in the ender chest");
            require(inventory.clearEnderChestItem(26) && !inventory.enderChestItem(27),
                    "the ender chest was not cleared");
            require(!inventory.enderChestItem(26) || inventory.enderChestItem(26)->isEmpty(), "the stone stayed");

            inventory.clear();
            for (uint32_t slot = 0; slot < 36; ++slot)
                require(!inventory.item(slot) || inventory.item(slot)->isEmpty(), "clearing left an item");
            require((!inventory.armor(ArmorSlot::Head) || inventory.armor(ArmorSlot::Head)->isEmpty())
                            && (!inventory.offhand() || inventory.offhand()->isEmpty()),
                    "clearing left the armour or the off hand");
        }

        void cooldowns(Server &server) {
            const Item pearl = *Item::create("ender_pearl");
            require(server.player().itemCooldown(pearl) == 0 && server.player().startItemCooldown(pearl, 20),
                    "the cooldown did not start");
            same(server.player().itemCooldown(pearl), 20, "the cooldown");
            require(!server.player().startItemCooldown(pearl, 0) && !server.player().startItemCooldown(pearl, -5),
                    "a cooldown of no time");
        }

        void spawnPoint(Server &server) {
            const Player player = server.player();
            falcon::BlockPos position;
            falcon::Dimension dimension = falcon::Dimension::TheEnd;
            player.clearSpawnPoint();
            require(!player.spawnPoint(position, dimension), "a spawn point out of nowhere");
            const auto nether = *falcon::Server::level(falcon::Dimension::Nether);
            require(player.setSpawnPoint(nether, {3, 90, -4}) && player.spawnPoint(position, dimension),
                    "no spawn point");
            require(position == falcon::BlockPos(3, 90, -4) && dimension == falcon::Dimension::Nether,
                    "the spawn point came back elsewhere");
            require(!player.setSpawnPoint(nether, {3, 5000, -4}), "a spawn point above the world");
            player.clearSpawnPoint();
            require(!player.spawnPoint(position, dimension), "the spawn point stayed");
        }

        void skin(Server &server) {
            const Player player = server.player();
            falcon::SkinImage image;
            image.width = 64;
            image.height = 64;
            image.rgba.assign(64 * 64 * 4, 0x7f);
            require(player.setSkin("surface.skin", image), "the skin was refused");
            same(player.skinId(), std::string("surface.skin"), "the skin id");
            const falcon::SkinImage worn = player.skinImage();
            require(worn.width == 64 && worn.height == 64 && worn.rgba == image.rgba, "the skin came back changed");
            same(server.sent<PlayerSkinPacket>().mSkin.mSkinId, std::string("surface.skin"), "the skin sent");
            image.height = 32;
            require(!player.setSkin("surface.skin", image) && !player.setSkin("", image), "a broken skin was taken");
        }

        void visibility(Server &server) {
            ServerPlayer &other = server.join("Viewer", 7002, Vector3f(4.5f, 100.0f, 4.5f));
            const Player target = server.player();
            const Player viewer = Server::of(other);
            target.spawnTo(viewer);
            require(target.isSpawnedTo(viewer) && !viewer.isSpawnedTo(target),
                    "the player was not shown to one viewer");
            same(server.sentCount(id(MinecraftPacketIds::AddPlayer), "Viewer"), (size_t) 1, "the players shown");
            target.despawnFrom(viewer);
            require(!target.isSpawnedTo(viewer), "the player is still shown");
            same(server.sentCount(id(MinecraftPacketIds::RemoveActor), "Viewer"), (size_t) 1, "the players removed");
            target.spawnTo(viewer);
            target.despawnFrom(viewer, false);
            same(server.sentCount(id(MinecraftPacketIds::RemoveActor), "Viewer"), (size_t) 1,
                 "a silent despawn was sent");
            target.setVisibleTo(viewer, false);
            server.mOwner.updatePlayerVisibility();
            require(!target.isSpawnedTo(viewer), "a hidden player came back");
            target.setVisibleTo(viewer, true);
            require(target.isSpawnedTo(viewer), "the player stayed hidden");
        }

        void forms(Server &server) {
            const Player player = server.player();
            require(player.sendForm("") == 0, "an empty form was sent");
            const uint32_t form = player.sendForm(R"({"type":"form","title":"T","content":"","buttons":[]})");
            require(form != 0, "the form was refused");
            server.flush();
            const auto request = server.sent<ModalFormRequestPacket>();
            require(request.mFormId == form && request.mFormData.find("\"T\"") != std::string::npos,
                    "another form was sent");
            require(player.closeForms(), "the close was refused");
            server.flush();
            same(server.sentCount(id(MinecraftPacketIds::ClientboundCloseForm)), (size_t) 1, "the closes sent");

            require(player.transfer("example.org", 19133) && !player.transfer("", 19132) && !player.transfer("a", 0)
                            && !player.transfer("a", 65536),
                    "the addresses taken");
            server.flush();
            const auto transfer = server.sent<TransferPacket>();
            require(transfer.mAddress == "example.org" && transfer.mPort == 19133, "another address was sent");
        }

        void kick(Server &server) {
            server.player().kick("Too good");
            require(!server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()), "the kick did not wait its turn");
            server.flush();
            require(server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()), "the player was not kicked");
            require(server.lastSent(id(MinecraftPacketIds::Disconnect)).mBody.find("Too good") != std::string::npos,
                    "the client was not told why");
        }

        void simulated(Server &server) {
            require(!server.player().isSimulated() && !server.player().removeSimulated(), "a client is simulated");
            const auto bot = falcon::Server::spawnSimulatedPlayer("Bot", server.world(), {4.5, 100, 4.5}, 90,
                                                                  falcon::GameMode::Creative);
            require(bot && bot->isSimulated() && bot->name() == "Bot" && bot->gameMode() == falcon::GameMode::Creative,
                    "the simulated player is another");
            near(bot->entity().rotation().y, 90, "where it looks");
            require(!falcon::Server::spawnSimulatedPlayer("bot", server.world(), {4.5, 100, 4.5})
                            && !falcon::Server::spawnSimulatedPlayer("", server.world(), {4.5, 100, 4.5})
                            && !falcon::Server::spawnSimulatedPlayer("High", server.world(), {4.5, 9999, 4.5}),
                    "a simulated player that cannot be was spawned");
            require(bot->removeSimulated(), "the simulated player stays");
            ServerTickProbe::removeSimulated(server.mOwner);
            require(!falcon::Server::findPlayer("Bot"), "the simulated player is still online");
        }

        void permissions(Server &server) {
            const Player player = server.player();
            using falcon::PermissionDefault;
            const falcon::Permissions &nodes = server.plugin().permissions();
            require(nodes.add("surface.all", PermissionDefault::True) && nodes.add("surface.ops")
                            && nodes.add("surface.none", PermissionDefault::False) && !nodes.add(""),
                    "the permissions were not registered");
            require(player.hasPermission("surface.all") && !player.hasPermission("surface.ops")
                            && !player.hasPermission("surface.none"),
                    "the defaults do not hold");
            same(player.permissionOverride("surface.all"), 0, "a default is an override");
            player.setPermission("surface.none");
            require(player.hasPermission("surface.none") && player.permissionOverride("surface.none") == 1,
                    "the permission was not given");
            player.setPermission("surface.all", false);
            require(!player.hasPermission("surface.all") && player.permissionOverride("surface.all") == -1,
                    "the permission was not taken");
            player.unsetPermission("surface.all");
            require(player.hasPermission("surface.all") && player.permissionOverride("surface.all") == 0,
                    "the default did not come back");
            player.setOperator(true);
            require(player.hasPermission("surface.ops"), "an operator lacks an operator's permission");
        }

        void packets(Server &server) {
            const Player player = server.player();
            const std::string body("\x01\x02\x03", 3);
            require(player.sendPacket(id(MinecraftPacketIds::Animate), body), "the packet was refused");
            require(server.lastSent(id(MinecraftPacketIds::Animate)).mBody == body, "the packet was sent changed");
            require(player.sendPacket(id(MinecraftPacketIds::Animate), std::vector<uint8_t>()),
                    "an empty body was refused");
            require(!player.sendPacket(0x400, body), "a packet id past the last one was sent");
            require(player.sendCommands() && server.sentCount(id(MinecraftPacketIds::AvailableCommands)) == 1,
                    "the commands were not sent");
        }

        void shownBlocks(Server &server) {
            const Player player = server.player();
            require(player.sendBlock({5, 102, 5}, "glass"), "the block was not shown");
            const auto shown = server.sent<UpdateBlockPacket>();
            require(shown.mBlockPosition == Vector3i(5, 102, 5)
                            && shown.mRuntimeId == falcon::Server::blockNetworkId("glass"),
                    "another block was shown");
            require(server.blockAt(Vector3i(5, 102, 5)) == "minecraft:air", "the shown block entered the world");
            require(player.sendBlockAtLayer({5, 102, 5}, 1, "water"), "the water was not shown");
            same(server.sent<UpdateBlockPacket>().mDataLayer, (uint32_t) 1, "the layer of the water");
            same(server.mPlayer.getShownBlocks().size(), (size_t) 2, "the blocks shown");
            require(player.resetBlock({5, 102, 5}) && server.mPlayer.getShownBlocks().isEmpty(),
                    "the blocks are still shown");
            require(!player.sendBlock({5, 102, 5}, "nothing") && !player.sendBlock({5, 9999, 5}, "glass")
                            && !player.sendBlock({5000, 100, 5}, "glass")
                            && !player.sendBlockAtLayer({5, 102, 5}, 2, "glass") && !player.resetBlock({5000, 100, 5}),
                    "a block nobody can show was shown");
        }

        void chatAndCommands(Server &server) {
            const Player player = server.player();
            require(player.setChatStyle(falcon::ChatStyle::NamePrefix, "[A] ")
                            && player.setChatStyle(falcon::ChatStyle::NameSuffix, " [Z]")
                            && player.setChatStyle(falcon::ChatStyle::MessagePrefix, "> ")
                            && !player.setChatStyle((falcon::ChatStyle) 3, "x"),
                    "the chat styles taken");
            require(player.chatStyle(falcon::ChatStyle::NamePrefix) == "[A] "
                            && player.chatStyle(falcon::ChatStyle::NameSuffix) == " [Z]"
                            && player.chatStyle(falcon::ChatStyle::MessagePrefix) == "> ",
                    "the chat style did not stay");
            require(player.chat("hello"), "the line was not said");
            const std::string line = server.lastSent(id(MinecraftPacketIds::Text)).mBody;
            require(line.find("hello") != std::string::npos && line.find("[A] ") != std::string::npos
                            && line.find(" [Z]") != std::string::npos && line.find("> ") != std::string::npos,
                    "the line was sent without its style");
            require(!player.chat("") && !player.chat("  \n"), "an empty line was said");

            require(!player.executeCommand("") && !player.executeCommand("nosuchcommand"), "an unknown command ran");
            player.setOperator(true);
            require(player.executeCommand("tag @s add typed") && player.entity().hasTag("typed"),
                    "the command did not run as the player");
        }

        void windows(Server &server) {
            const Player player = server.player();
            int closes = 0;
            const uint32_t window = player.openWindow(0, {2, 102, 2}, 27, [&] { ++closes; });
            require(window != 0 && player.openWindow(0, {2, 102, 2}, 27) == 0
                            && player.openWindow(0, {2, 102, 2}, 0) == 0,
                    "the windows opened");
            require(player.setWindowItem(window, 26, *Item::create("diamond", 5))
                            && !player.setWindowItem(window, 27, *Item::create("diamond", 5)),
                    "the slots of the window");
            require(player.windowItem(window, 26)->count() == 5 && !player.windowItem(window, 27)
                            && !player.windowItem(window + 1, 26),
                    "the diamonds are elsewhere");
            player.closeWindow(window + 1);
            same(closes, 0, "another window's close");
            player.closeWindow(window);
            same(closes, 1, "the closes");
            require(!player.windowItem(window, 26), "a closed window is read");
        }

        void containers(Server &server) {
            using falcon::Container;
            using falcon::ContainerCloseReason;
            using falcon::ContainerOpenResult;
            const Player player = server.player();
            InventoryManager &inventories = server.mPlayer.getInventoryManager();
            require(!Container::create(0) && !Container::create(Container::MAX_SIZE + 1), "a container of a bad size");
            std::vector<ContainerCloseReason> reasons;
            {
                Container container = *Container::create(54);
                same(container.size(), (uint32_t) 54, "the size");
                require(container.setItem(53, *Item::create("diamond", 5))
                                && !container.setItem(54, *Item::create("diamond")),
                        "the slots of the container");
                same(container.item(53)->count(), (uint32_t) 5, "the diamonds");
                require(container.clearItem(53) && (!container.item(53) || container.item(53)->isEmpty())
                                && !container.item(54),
                        "the diamonds stayed");

                require(Container::supportedBy(player), "the player's version has no such screen");
                const auto open = [&] {
                    return container.open(player, "Menu", [&](const Player &, ContainerCloseReason reason) {
                        reasons.push_back(reason);
                    });
                };
                server.mPlayer.setSpawnChunksReady(false);
                require(open() == ContainerOpenResult::PlayerNotReady, "a loading player got the screen");
                server.mPlayer.setSpawnChunksReady(true);
                require(open() == ContainerOpenResult::Opened && open() == ContainerOpenResult::ScreenOpen,
                        "the screen did not open once");
                const auto sent = server.sent<VirtualContainerOpenPacket>();
                same(sent.mTitle, std::string("Menu"), "the title sent");
                require(container.close(player) && !container.close(player), "the screen was not closed once");
                inventories.onClientCloseVirtualContainer(sent.mSessionId, VirtualContainerCloseCause::UserClosed);
                require(reasons == std::vector<ContainerCloseReason>{ContainerCloseReason::ServerClosed},
                        "the close reason");

                int windowCloses = 0;
                const uint32_t window = container.openWindow(player, 0, {2, 102, 2},
                                                             [&](const Player &) { ++windowCloses; });
                require(window != 0 && container.close(player) && windowCloses == 1,
                        "the window did not open and close");
                inventories.onClientRemoveWindow((int) window);
            }
            require(inventories.getContainer() == nullptr, "a destroyed container is still open");
        }
    }

    std::vector<Case> playerCases() {
        return {{"identity", &identity},
                {"modes", &modes},
                {"hunger-and-experience", &hungerAndExperience},
                {"inventory", &inventory},
                {"cooldowns", &cooldowns},
                {"spawn-point", &spawnPoint},
                {"skin", &skin},
                {"visibility", &visibility},
                {"forms", &forms},
                {"kick", &kick},
                {"simulated", &simulated},
                {"permissions", &permissions},
                {"packets", &packets},
                {"shown-blocks", &shownBlocks},
                {"chat-and-commands", &chatAndCommands},
                {"windows", &windows},
                {"containers", &containers}};
    }
}

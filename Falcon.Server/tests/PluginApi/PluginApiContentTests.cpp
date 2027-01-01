#include "PluginApiTestSupport.h"

#include "Core/Archive/ZipArchive.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Resources/ResourcePackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Content;
        using falcon::Item;
        using falcon::Player;

        void items(Server &server) {
            const Content &content = server.plugin().content();
            int uses = 0;
            BlockPos clicked;
            uint32_t face = 9;
            falcon::CustomItem wand;
            wand.identifier = "surface:wand";
            wand.displayName = "Wand";
            wand.maxStackSize = 12;
            wand.maxDurability = 31;
            wand.onUse = [&](Player &player, Item &item) {
                uses += player.name() == "Tester" && item.identifier() == "surface:wand" ? 1 : 100;
                return true;
            };
            wand.onUseOnBlock = [&](Player &, Item &item, const BlockPos &position, uint32_t side) {
                clicked = position;
                face = side;
                return item.identifier() == "surface:wand";
            };
            require(content.item(wand) && !content.item(wand), "the wand was not registered once");
            const auto info = falcon::Server::itemInfo("surface:wand");
            require(info && std::string(info->name) == "Wand" && info->maxStackSize == 12 && info->maxDurability == 31,
                    "what the server knows of the wand");
            server.hold("surface:wand");
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            same(uses, 1, "the uses");
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            require(clicked == BlockPos(4, 99, 2) && face == 1, "the block clicked with the wand");

            falcon::CustomItem bad;
            for (const char *identifier: {"", "wand", "minecraft:wand", ":wand", "surface:"}) {
                bad.identifier = identifier;
                require(!content.item(bad), std::string("the item '") + identifier + "' was registered");
            }

            falcon::CustomItem snack;
            snack.identifier = "surface:snack";
            snack.components = R"({"minecraft:food":{"nutrition":4,"saturation_modifier":0.5},
                                   "minecraft:use_modifiers":{"use_duration":1.0}})";
            require(content.item(snack), "the snack was refused");
            const auto food = falcon::Server::itemInfo("surface:snack");
            require(food && food->nutrition == 4 && food->saturation > 0, "the server does not know the snack is food");
            snack.identifier = "surface:broken";
            snack.components = "[]";
            require(!content.item(snack), "components that are no object");
        }

        void blocks(Server &server) {
            const Content &content = server.plugin().content();
            int interactions = 0;
            BlockPos broken;
            falcon::CustomBlock lamp;
            lamp.identifier = "surface:lamp";
            lamp.displayName = "Lamp";
            lamp.destroyTime = 0.5f;
            lamp.lightEmission = 9;
            lamp.drop = "minecraft:glowstone_dust";
            lamp.onInteract = [&](Player &player, const BlockPos &position, uint32_t side) {
                interactions += player.name() == "Tester" && position == BlockPos(4, 100, 2) && side == 1 ? 1 : 100;
                return true;
            };
            lamp.onBreak = [&](Player &, const BlockPos &position) { broken = position; };
            require(content.block(lamp) && !content.block(lamp), "the lamp was not registered once");
            require(server.world().setBlock({4, 100, 2}, "surface:lamp")
                            && server.blockAt(Vector3i(4, 100, 2)) == "surface:lamp",
                    "the lamp was not placed");
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            same(interactions, 1, "the interactions");
            BlockActionHandler::breakBlock(server.mOwner, server.mPlayer, Vector3i(4, 100, 2));
            require(broken == BlockPos(4, 100, 2) && server.blockAt(Vector3i(4, 100, 2)) == "minecraft:air",
                    "the lamp was not broken");
            const auto drops = server.world().queryEntities([] {
                falcon::EntityQuery query;
                query.type = "item";
                query.includeItems = true;
                return query;
            }());
            require(drops.size() == 1 && drops[0].droppedItem()->identifier() == "minecraft:glowstone_dust",
                    "the drop");

            falcon::CustomBlock ice;
            ice.identifier = "surface:ice";
            ice.components = R"({"minecraft:friction":0.05,"minecraft:light_emission":3})";
            require(content.block(ice), "the block with components was refused");
            const CustomBlockDefinition *stored = CustomContentRegistry::getInstance().findBlock("surface:ice");
            require(stored != nullptr && stored->mFriction == 0.05f && stored->mLightEmission == 3,
                    "the components were lost");
            const auto info = falcon::Server::blockInfo("surface:lamp");
            require(info && std::string(info->name) == "Lamp" && info->lightEmission == 9,
                    "the server knows nothing of the block a plugin made");
            ice.identifier = "surface:bad";
            ice.components = "{";
            require(!content.block(ice), "components that are no json");
            ice.components.clear();
            ice.identifier = "minecraft:bad";
            require(!content.block(ice), "a block of the game's namespace");
        }

        void entities(Server &server) {
            const Content &content = server.plugin().content();
            int ticks = 0;
            int interactions = 0;
            falcon::CustomEntity ghost;
            ghost.identifier = "surface:ghost";
            ghost.width = 1;
            ghost.height = 2;
            ghost.maxHealth = 33;
            ghost.onTick = [&](falcon::Entity &entity) { ticks += entity.type() == "surface:ghost" ? 1 : 100; };
            ghost.onInteract = [&](falcon::Entity &entity, Player &player) {
                interactions += entity.type() == "surface:ghost" && player.name() == "Tester" ? 1 : 100;
                return true;
            };
            require(content.entity(ghost) && !content.entity(ghost), "the ghost was not registered once");
            const falcon::Entity spawned = server.spawn("surface:ghost", {4.5, 100, 2.5});
            require(spawned.width() == 1 && spawned.height() == 2 && spawned.maxHealth() == 33
                            && spawned.health() == 33,
                    "the ghost is another");
            static_cast<ServerActor &>(Server::actorOf(spawned)).tick(server.mOwner);
            same(ticks, 1, "the ticks");
            server.clickEntity(server.mPlayer, spawned, false);
            same(interactions, 1, "the interactions");

            require(spawned.setSize(3, 0.5f) && spawned.width() == 3 && spawned.height() == 0.5f, "the size");
            require(!spawned.setSize(-1, 1) && !spawned.setSize(std::nanf(""), 1)
                            && !server.player().entity().setSize(1, 1),
                    "a size that cannot be");
            require(!spawned.isPluginDrawn() && spawned.setPluginDrawn(true) && spawned.isPluginDrawn()
                            && spawned.setPluginDrawn(false) && !spawned.isPluginDrawn()
                            && !server.player().entity().setPluginDrawn(true),
                    "who draws the ghost");

            falcon::CustomEntity boss;
            boss.identifier = "surface:boss";
            boss.components = R"({"minecraft:health":{"value":60,"max":80},"minecraft:movement":{"value":0.4}})";
            require(content.entity(boss), "the boss was refused");
            const falcon::Entity big = server.spawn("surface:boss", {6.5, 100, 2.5});
            require(big.health() == 60 && big.maxHealth() == 80 && big.hasComponent("minecraft:movement"),
                    "the components");
            boss.identifier = "surface:bad";
            boss.components = "[1]";
            require(!content.entity(boss), "components that are no object");
        }

        std::vector<uint8_t> packOf(const std::string &uuid) {
            ZipWriter writer;
            writer.addFile("manifest.json",
                           R"({"header":{"uuid":")" + uuid + R"(","version":[1,2,3],"name":"Surface pack"}})");
            const std::string archive = writer.finish();
            return {archive.begin(), archive.end()};
        }

        void resourcePacks(Server &server) {
            const std::string first = "a3d60853-adde-4a23-a8a9-5e50aa433a77";
            const std::string second = "b3d60853-adde-4a23-a8a9-5e50aa433a77";
            require(server.plugin().replaceResourcePacks({{packOf(first), "key"}}, true), "the pack was refused");
            ResourcePackManager &packs = server.mOwner.getResourcePacks();
            require(packs.getOffer(false)->findById(first) != nullptr && packs.getOffer(false)->mRequired,
                    "the pack offered");
            require(!server.plugin().replaceResourcePacks({{{1, 2, 3}, ""}}, false)
                            && packs.getOffer(false)->findById(first) != nullptr,
                    "a broken pack changed the offer");

            // what one player is offered as it joins
            const NetworkIdentifier id("Joining", 7005);
            ServerPlayer &joining = server.mOwner.getPlayers().try_emplace(id, id, 7005, &server.mOwner).first->second;
            joining.setName("Joining");
            joining.setLoginState(ServerPlayer::LoginState::EncryptionHandshake);
            Watch<falcon::PlayerResourcePackOfferEvent> offer([&](falcon::PlayerResourcePackOfferEvent &event) {
                same(event.player().name(), std::string("Joining"), "the player");
                require(event.required(), "the packs are not required");
                const auto offered = event.packs();
                require(offered.size() == 1 && offered[0].id == first && offered[0].name == "Surface pack"
                                && offered[0].version == "1.2.3" && offered[0].contentKey == "key"
                                && offered[0].size > 0 && !offered[0].sha256.empty(),
                        "the packs offered");
                falcon::ResourcePackOfferEntry kept;
                kept.id = first;
                falcon::ResourcePackOfferEntry added;
                added.archive.data = packOf(second);
                require(event.packData(0) == packOf(first) && event.packData(9).empty(), "the data of the pack");
                require(event.replaceOffer({kept, added}, false), "the offer was not replaced");
                require(!event.required() && event.packs().size() == 2, "the offer did not change");
            });
            LoginHandler::claimSave(server.mOwner, id, joining);
            offer.expect(1, "the offer");
            const std::string sent = server.lastSent((uint32_t) MinecraftPacketIds::ResourcePacksInfo, "Joining").mBody;
            require(sent.find(second) != std::string::npos, "the packs were not sent");
            require(joining.getResourcePackOffer() != nullptr
                            && joining.getResourcePackOffer()->findById(second) != nullptr
                            && !joining.getResourcePackOffer()->mRequired,
                    "the player was not offered the new pack");
            same(joining.getResourcePackOffer()->findById(first)->mContentKey, std::string("key"),
                 "the key of the pack kept");
            require(packs.getOffer(false)->findById(second) == nullptr, "everyone was offered the new pack");
            require(server.plugin().replaceResourcePacks({}, false)
                            && packs.getOffer(false)->findById(first) == nullptr,
                    "the pack stayed");
        }

        void imageMaps(Server &server) {
            using falcon::ImageMaps;
            const falcon::Level world = server.world();
            const std::vector<uint8_t> red(128 * 128 * 4, 0xff);
            const int64_t map = ImageMaps::create(world, red);
            require(map != -1 && ImageMaps::isImageMap(world, map) && !ImageMaps::isImageMap(world, map + 99),
                    "the map");
            require(ImageMaps::create(world, {1, 2, 3}) == -1 && !ImageMaps::lastError().empty(),
                    "a map of three bytes");
            require(server.player().giveMap(map) && !server.player().giveMap(map + 99), "the map was not given");
            same(server.player().inventory().item(0)->identifier(), std::string("minecraft:filled_map"),
                 "what was given");
            require(ImageMaps::update(world, map, 120, 0, 8, 2, std::vector<uint8_t>(8 * 2 * 4, 0x10))
                            && !ImageMaps::update(world, map, 121, 0, 8, 2, std::vector<uint8_t>(8 * 2 * 4, 0x10))
                            && !ImageMaps::update(world, map + 99, 0, 0, 1, 1, std::vector<uint8_t>(4)),
                    "the areas updated");

            const falcon::ImageMapGrid grid = ImageMaps::create(world, std::vector<uint8_t>(64 * 32 * 4, 0x80), 64, 32,
                                                                2, 1, falcon::ImageFit::Stretch);
            require(grid.columns == 2 && grid.rows == 1 && grid.ids.size() == 2, "the grid");
            require(ImageMaps::create(world, {1, 2, 3}, 64, 32).empty()
                            && ImageMaps::create(world, red, 128, 128, 40, 1).empty(),
                    "a grid that cannot be");
            const std::vector<uint8_t> png = {
                    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44,
                    0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72,
                    0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xf8,
                    0xcf, 0xc0, 0xf0, 0x1f, 0x84, 0x19, 0x60, 0x0c, 0x00, 0x47, 0xca, 0x07, 0xf9, 0x1a, 0xb6,
                    0xf1, 0xa9, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
            const falcon::ImageMapGrid picture = ImageMaps::createFromPng(world, png, 1, 1);
            require(picture.ids.size() == 1 && ImageMaps::createFromPng(world, {1, 2, 3}).empty(), "the png");

            for (int32_t x = 4; x <= 5; ++x)
                server.setBlock(Vector3i(x, 101, 10), "stone");
            require(ImageMaps::place(world, {5, 101, 9}, falcon::WallFacing::North, grid, true)
                            || ImageMaps::place(world, {4, 101, 9}, falcon::WallFacing::North, grid, true),
                    "the picture was not hung: " + ImageMaps::lastError());
            require(server.blockAt(Vector3i(4, 101, 9)) == "minecraft:glow_frame"
                            && server.blockAt(Vector3i(5, 101, 9)) == "minecraft:glow_frame",
                    "no frames hang on the wall");
            require(!ImageMaps::place(world, {4, 101, 9}, (falcon::WallFacing) 0, grid)
                            && !ImageMaps::place(world, {4, 9999, 9}, falcon::WallFacing::North, grid),
                    "a picture on no wall");
            require(ImageMaps::remove(world, map) && !ImageMaps::remove(world, map)
                            && !ImageMaps::isImageMap(world, map),
                    "the map was not removed once");
        }

        void generators(Server &server) {
            falcon::WorldGenerator islands("surface:islands");
            const uint16_t stone = islands.block("minecraft:stone");
            const uint8_t desert = islands.biome("minecraft:desert");
            islands.generate = [stone, desert](falcon::GeneratedChunk &chunk) {
                for (int32_t x = chunk.minX(); x < chunk.minX() + 16; ++x) {
                    for (int32_t z = chunk.minZ(); z < chunk.minZ() + 16; ++z) {
                        chunk.setBlock(x, 64, z, stone);
                        chunk.setBiome(x, z, desert);
                    }
                }
            };
            require(falcon::Server::registerGenerator(islands) && !falcon::Server::registerGenerator(islands),
                    "the generator was not registered once");
            falcon::WorldGenerator bad("flat");
            bad.generate = islands.generate;
            require(!falcon::Server::registerGenerator(bad), "the game's own generator was replaced");

            std::vector<std::string> opened;
            Watch<falcon::WorldInitEvent> init([&](falcon::WorldInitEvent &event) {
                opened.push_back("init " + event.world());
                require(event.level().dimension() == falcon::Dimension::Overworld, "the level of the new world");
            });
            Watch<falcon::WorldLoadEvent> load(
                    [&](falcon::WorldLoadEvent &event) { opened.push_back("load " + event.world()); });
            require(falcon::Server::createWorld("Islands", "surface:islands", "7")
                            && !falcon::Server::createWorld("Islands", "flat")
                            && !falcon::Server::createWorld("Other", "no_such_generator"),
                    "the worlds created");
            require(opened == std::vector<std::string>{"init Islands", "load Islands"}, "the events of a new world");
            init.expect(1, "the new world");
            load.expect(1, "the loaded world");
            const auto level = falcon::Server::level("Islands", falcon::Dimension::Overworld);
            require(level && level->loadChunk(2, 2) && level->blockName({40, 64, 40}) == "minecraft:stone"
                            && level->blockName({40, 65, 40}) == "minecraft:air"
                            && level->biome({40, 64, 40}) == "minecraft:desert",
                    "the terrain is not the plugin's");
            const auto worlds = falcon::Server::worlds();
            require(worlds.size() == 2 && std::find(worlds.begin(), worlds.end(), "Islands") != worlds.end()
                            && std::find(worlds.begin(), worlds.end(), falcon::Server::defaultWorld()) != worlds.end(),
                    "the worlds listed");

            bool refuse = true;
            Watch<falcon::WorldUnloadEvent> unload([&](falcon::WorldUnloadEvent &event) {
                same(event.world(), std::string("Islands"), "the world unloaded");
                event.setCancelled(refuse);
            });
            Watch<falcon::WorldSaveEvent> save([&](falcon::WorldSaveEvent &event) {
                same(event.world(), std::string("Islands"), "the world saved");
            });
            require(!falcon::Server::unloadWorld("Islands") && falcon::Server::worlds().size() == 2,
                    "a refused unload");
            refuse = false;
            require(falcon::Server::unloadWorld("Islands"), "the unload was refused");
            for (int tick = 0; tick < 200 && falcon::Server::worlds().size() == 2; ++tick)
                server.tick();
            same(falcon::Server::worlds().size(), (size_t) 1, "the worlds left");
            unload.expect(2, "the unloads");
            save.atLeastOnce("the save before an unload");
            require(falcon::Server::loadWorld("Islands") && !falcon::Server::loadWorld("Nowhere")
                            && !falcon::Server::unloadWorld("Nowhere")
                            && !falcon::Server::unloadWorld(falcon::Server::defaultWorld()),
                    "the worlds loaded again");
            const auto again = falcon::Server::level("Islands", falcon::Dimension::Overworld);
            require(again && again->loadChunk(2, 2) && again->blockName({40, 64, 40}) == "minecraft:stone",
                    "the saved world lost its terrain");
            require(falcon::Server::loadWorld("Fresh", true, "3") && falcon::Server::worlds().size() == 3,
                    "a world made by loading");
        }

        void middlewares(Server &server) {
            using falcon::MiddlewareContext;
            using falcon::MiddlewareStep;
            const falcon::Middlewares &middlewares = server.plugin().middlewares();
            std::vector<MiddlewareContext> held;
            falcon::Middleware chat;
            chat.name = "chat";
            chat.step = MiddlewareStep::Packet;
            chat.packets = {(uint32_t) MinecraftPacketIds::Text};
            chat.handle = [&](const MiddlewareContext &context) { held.push_back(context); };
            const uint64_t everyone = middlewares.add(chat);
            require(everyone != 0, "the middleware was refused");
            Watch<falcon::PlayerChatEvent> said;
            TextPacket line;
            line.mType = TextPacket::Type::Chat;
            line.mSourceName = "Tester";
            line.mMessage = "hello";
            server.receive(server.mPlayer, line);
            said.expect(0, "the held line");
            require(held.size() == 1 && held[0].packetId() == (uint32_t) MinecraftPacketIds::Text
                            && held[0].data().find("hello") != std::string::npos && held[0].player()->name() == "Tester"
                            && held[0].step() == MiddlewareStep::Packet,
                    "what the middleware was given");
            held[0].next();
            said.expect(1, "the released line");
            server.receive(server.mPlayer, line);
            held.at(1).drop();
            said.expect(0, "the dropped line");
            require(middlewares.remove(everyone) && !middlewares.remove(everyone),
                    "the middleware was not removed once");

            held.clear();
            ServerPlayer &other = server.join("Other", 7002, Vector3f(4.5f, 100.0f, 4.5f));
            const uint64_t one = middlewares.add(Server::of(other), chat);
            require(one != 0, "the player's middleware was refused");
            server.receive(server.mPlayer, line);
            require(held.empty(), "another player waits");
            server.receive(other, line);
            require(held.size() == 1 && held[0].playerId() == 7002, "the player does not wait");
            held[0].disconnect("enough");
            require(server.mOwner.isLeaving(other.getNetworkIdentifier()), "the player was not disconnected");
            chat.packets.clear();
            require(middlewares.add(chat) == 0, "a packet middleware without packets");
        }
    }

    std::vector<Case> contentCases() {
        return {{"items", &items},
                {"blocks", &blocks},
                {"entities", &entities},
                {"packs", &resourcePacks},
                {"image-maps", &imageMaps},
                {"generators", &generators},
                {"middlewares", &middlewares}};
    }
}

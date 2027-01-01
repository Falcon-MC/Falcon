#include "PluginApiTestSupport.h"

#include "World/Level/Structure/McStructure.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Level;
        using falcon::Vec3;

        const char *const CHEST = "minecraft:chest";

        void blocks(Server &server) {
            const Level world = server.world();
            require(world.valid() && world.dimension() == falcon::Dimension::Overworld && !world.name().empty(),
                    "the level");
            same(world.blockName({5, 99, 5}), std::string("minecraft:stone"), "the floor");
            require(world.setBlock({5, 100, 5}, "oak_log", R"({"pillar_axis":"x"})"), "the log was refused");
            require(world.getBlock({5, 100, 5}).name == "minecraft:oak_log"
                            && world.blockStates({5, 100, 5}) == R"({"pillar_axis":"x"})",
                    "another log was placed");
            require(!world.setBlock({5, 100, 5}, "no_such_block") && !world.setBlock({5, 9999, 5}, "stone")
                            && !world.setBlock({5000, 100, 5}, "stone") && !world.setBlock({5, 100, 5}, "oak_log", "{")
                            && !world.setBlock({5, 100, 5}, "oak_log", R"({"pillar_axis":"q"})")
                            && !world.setBlock({5, 100, 5}, "oak_log", R"({"colour":1})")
                            && !world.setBlock({5, 100, 5}, "wheat", R"({"growth":2.5})")
                            && !world.setBlock({5, 100, 5}, "wheat", R"({"growth":4294967298})"),
                    "a block that cannot be was placed");
            same(world.blockName({5000, 100, 5}), std::string("minecraft:air"), "a block in no chunk");

            require(world.setBlock({3, 100, 9}, "oak_stairs") && world.setBlockAtLayer({3, 100, 9}, 1, "water")
                            && world.blockAtLayer({3, 100, 9}, 1)->name == "minecraft:water"
                            && world.blockAtLayer({3, 100, 9}, 0)->name == "minecraft:oak_stairs",
                    "the water in the stairs");
            require(!world.blockAtLayer({5, 100, 5}, 2) && !world.setBlockAtLayer({5, 100, 5}, 2, "water")
                            && !world.blockAtLayer({5000, 100, 5}, 0),
                    "a third layer");

            require(world.breakBlock({5, 100, 5}) && server.blockAt(Vector3i(5, 100, 5)) != "minecraft:oak_log",
                    "the log still stands");
            require(server.mOwner.getItemEntities().size() == 1, "the log dropped nothing");
            require(world.setBlock({7, 100, 5}, "stone") && world.breakBlock({7, 100, 5}, false)
                            && !world.breakBlock({7, 100, 5}) && server.mOwner.getItemEntities().size() == 1,
                    "a silent break dropped something, or air broke");

            same(world.minHeight(), -64, "the lowest block");
            same(world.maxHeight(), 319, "the highest block");
            same(world.highestBlockY(1, 1), 99, "the highest block of the floor");
            require(world.setBlock({1, 104, 1}, "short_grass"), "the grass was refused");
            require(world.topBlockY(1, 1) == 104 && world.topBlockY(1, 1, true) == 99 && !world.topBlockY(5000, 1),
                    "the top of a column");
        }

        void chunks(Server &server) {
            const auto nether = *falcon::Server::level(falcon::Dimension::Nether);
            require(!nether.isChunkLoaded(3, 3) && nether.loadChunk(3, 3) && nether.isChunkLoaded(3, 3),
                    "the chunk was not loaded");
            require(!server.world().loadChunk(1 << 28, 0), "a chunk past the world was loaded");
            require(server.world().isChunkLoaded(0, 0) && !server.world().isChunkLoaded(40, 40), "the loaded chunks");
            require(falcon::Server::level(falcon::Server::defaultWorld(), falcon::Dimension::Nether)->handle()
                                    == nether.handle()
                            && !falcon::Server::level("nowhere", falcon::Dimension::Nether)
                            && !falcon::Server::level((falcon::Dimension) 7),
                    "the levels by name");
            require(falcon::Server::level(falcon::Dimension::TheEnd)->dimension() == falcon::Dimension::TheEnd,
                    "the end");
        }

        void timeAndWeather(Server &server) {
            const Level world = server.world();
            world.setTime(6000);
            same(world.time(), (int64_t) 6000, "the time");
            require(!world.isRaining() && !world.isThundering(), "it rains already");
            world.setRaining(true);
            require(world.isRaining(), "it does not rain");
            world.setThundering(true);
            require(world.isThundering(), "it does not thunder");
            world.setThundering(false);
            world.setRaining(false);
            require(!world.isRaining() && !world.isThundering(), "the weather stayed");

            require(world.setSpawnPosition({300, 70, 300}) && world.spawnPosition() == Vec3(300, 70, 300), "the spawn");
            require(!world.setSpawnPosition({300, 7000, 300}), "a spawn above the world");
        }

        void explosionsAndLightning(Server &server) {
            const Level world = server.world();
            require(world.setBlock({10, 100, 10}, "dirt"), "the dirt was refused");
            world.createExplosion({10.5, 101.5, 10.5}, 3, false);
            same(server.blockAt(Vector3i(10, 100, 10)), std::string("minecraft:dirt"),
                 "an explosion that breaks nothing");
            world.createExplosion({10.5, 101.5, 10.5}, 3);
            same(server.blockAt(Vector3i(10, 100, 10)), std::string("minecraft:air"), "an explosion over dirt");
            const size_t before = world.entities().size();
            world.strikeLightning({12.5, 100, 12.5});
            require(world.entities().size() > before || server.blockAt(Vector3i(12, 100, 12)) == "minecraft:fire",
                    "no lightning struck");
        }

        void blockEntities(Server &server) {
            const Level world = server.world();
            require(world.containerSize({6, 100, 6}) == 0 && !world.containerItem({6, 100, 6}, 0),
                    "air is a container");
            require(world.setBlock({6, 100, 6}, CHEST), "the chest was refused");
            same(world.containerSize({6, 100, 6}), (uint32_t) 27, "the slots of a chest");
            const falcon::Item diamonds = *falcon::Item::create("diamond", 9);
            require(world.setContainerItem({6, 100, 6}, 26, diamonds)
                            && !world.setContainerItem({6, 100, 6}, 27, diamonds),
                    "the slots taken");
            same(world.containerItem({6, 100, 6}, 26)->count(), (uint32_t) 9, "the diamonds");
            require(world.clearContainerItem({6, 100, 6}, 26)
                            && (!world.containerItem({6, 100, 6}, 26)
                                || world.containerItem({6, 100, 6}, 26)->isEmpty()),
                    "the diamonds stayed");

            require(!world.signText({8, 100, 6}) && world.setBlock({8, 100, 6}, "standing_sign"),
                    "the sign was refused");
            require(world.setSignText({8, 100, 6}, "front\nline")
                            && world.setSignText({8, 100, 6}, "back", falcon::SignSide::Back),
                    "the texts were refused");
            require(world.signText({8, 100, 6}) == "front\nline"
                            && world.signText({8, 100, 6}, falcon::SignSide::Back) == "back"
                            && !world.signText({8, 100, 6}, (falcon::SignSide) 2)
                            && !world.setSignText({6, 100, 6}, "a chest"),
                    "the texts did not stay");
        }

        void rulesAndBiomes(Server &server) {
            const Level world = server.world();
            const auto rules = world.gameRules();
            require(rules.size() > 20, "the game rules are not listed");
            for (const std::string &rule: rules)
                require(world.gameRule(rule).has_value(), rule + " has no value");
            require(world.setGameRule("keepinventory", "true") && world.gameRule("keepinventory") == "true",
                    "a yes or no rule");
            require(world.setGameRule("randomtickspeed", "7") && world.gameRule("randomtickspeed") == "7",
                    "a number rule");
            require(!world.setGameRule("keepinventory", "maybe") && !world.setGameRule("nothing", "1")
                            && !world.gameRule("nothing"),
                    "a rule that cannot be");
            require(world.biome({1, 100, 1}).rfind("minecraft:", 0) == 0 && world.biome({1, 9999, 1}).empty(),
                    "the biome");
        }

        void rays(Server &server) {
            const Level world = server.world();
            const falcon::Entity pig = server.spawn("pig", {10.5, 100, 2.5});
            const auto hit = world.raycastBlock({8.5, 105, 8.5}, {0, -3, 0}, 20);
            require(hit && hit->block == BlockPos(8, 99, 8) && hit->face == falcon::BlockFace::Up,
                    "the floor was not hit");
            near(hit->distance, 5, "how far the floor is");
            near(hit->position.y, 100, "where the floor was hit");
            require(!world.raycastBlock({8.5, 105, 8.5}, {0, -1, 0}, 3)
                            && !world.raycastBlock({8.5, 105, 8.5}, {0, 0, 0}, 3)
                            && !world.raycastBlock({8.5, 105, 8.5}, {0, -1, 0}, -3)
                            && !world.raycastBlock({std::nan(""), 105, 8.5}, {0, -1, 0}, 30),
                    "a ray that reaches nothing hit");
            require(world.setBlock({8, 102, 8}, "water")
                            && world.raycastBlock({8.5, 105, 8.5}, {0, -1, 0}, 20)->block.y == 99
                            && world.raycastBlock({8.5, 105, 8.5}, {0, -1, 0}, 20, true)->block.y == 102,
                    "the water in the way");
            require(world.setBlock({8, 103, 8}, "short_grass")
                            && world.raycastBlock({8.5, 105, 8.5}, {0, -1, 0}, 20, false, true)->block.y == 103,
                    "the grass in the way");

            const auto seen = world.raycastEntity({6.5, 100.4, 2.5}, {1, 0, 0}, 10);
            require(seen && seen->entity.handle() == pig.handle(), "the pig was not hit");
            near(seen->distance, 4 - pig.width() / 2, "how far the pig is");
            require(!world.raycastEntity({6.5, 100.4, 2.5}, {1, 0, 0}, 10, pig)
                            && !world.raycastEntity({6.5, 100.4, 2.5}, {1, 0, 0}, 2),
                    "the pig was hit anyway");
            require(!world.raycastEntity({std::nan(""), 100.4, 2.5}, {1, 0, 0}, 10), "a ray from nowhere hit");
        }

        void queries(Server &server) {
            const Level world = server.world();
            const falcon::Entity pig = server.spawn("pig", {10.5, 100, 2.5});
            const falcon::Entity zombie = server.spawn("zombie", {12.5, 100, 2.5});
            require(pig.addTag("pink"), "the tag was refused");
            zombie.setNameTag("Zed");
            const auto inside = world.entitiesInBox({13, 101, 3}, {10, 100, 2});
            same(inside.size(), (size_t) 2, "the box holds the pig and the zombie");
            require(world.entitiesInBox({0, 200, 0}, {1, 201, 1}).empty()
                            && world.entitiesInBox({std::nan(""), 0, 0}, {std::nan(""), 0, 0}).empty(),
                    "an empty box holds something");

            const auto one = [&](const falcon::EntityQuery &query, const falcon::Entity &expected,
                                 const std::string &what) {
                const auto found = world.queryEntities(query);
                require(found.size() == 1 && found[0].handle() == expected.handle(), what);
            };
            falcon::EntityQuery query;
            query.type = "pig";
            one(query, pig, "the query by type");
            query = {};
            query.family = "monster";
            one(query, zombie, "the query by family");
            query = {};
            query.tag = "pink";
            one(query, pig, "the query by tag");
            query = {};
            query.name = "Zed";
            one(query, zombie, "the query by name");
            query = {};
            query.location = {2.5, 100, 2.5};
            query.radius = 1;
            one(query, server.player().entity(), "the query by distance");
            query.radius = -1;
            query.sort = falcon::EntitySort::Farthest;
            query.limit = 1;
            one(query, zombie, "the farthest entity");
            query.sort = falcon::EntitySort::Nearest;
            query.limit = 0;
            same(world.queryEntities(query).size(), (size_t) 3, "every entity");
            world.dropItem({4.5, 101, 4.5}, *falcon::Item::create("stone"));
            same(world.queryEntities({}).size(), (size_t) 3, "the dropped item without asking");
            query = {};
            query.includeItems = true;
            same(world.queryEntities(query).size(), (size_t) 4, "the dropped item when asked");

            require(world.setBlock({5, 101, 5}, "smooth_stone_slab"), "the slab was refused");
            const auto boxes = world.collisionBoxes({5, 101, 5}, {6, 102, 6});
            require(boxes.size() == 1 && boxes[0].min.y == 101 && boxes[0].max.y == 101.5, "the box of a slab");
            same(world.lightLevel({5, 101, 5000}), -1, "the light in no chunk");
            same(world.skyLightLevel({5, 200, 5}), 15, "the light of the sky");
            require(world.lightLevel({5, 200, 5}) >= 0, "the light");
        }

        void regions(Server &server) {
            const Level world = server.world();
            const BlockPos low(8, 110, 8);
            const BlockPos high(10, 112, 10);
            same(world.fillBlocks(high, low, "stone"), (int64_t) 27, "the blocks filled");
            falcon::BlockFilter stone;
            stone.types = {"stone"};
            same(world.blocks(low, high, stone).size(), (size_t) 27, "the stone found");
            require(world.blocks(low, high, stone).front() == low, "where the stone is");
            falcon::BlockFilter tagged;
            tagged.tags = {"stone"};
            same(world.blocks(low, high, tagged).size(), (size_t) 27, "the blocks of a tag");
            falcon::BlockFilter other = stone;
            other.exclude = true;
            same(world.blocks(low, high, other).size(), (size_t) 0, "everything but stone");
            same(world.fillBlocks(low, low, "glass", "", other), (int64_t) 0, "a fill of what is not stone");
            same(world.fillBlocks(low, high, "no_such_block"), (int64_t) -1, "a fill of nothing");
            same(world.fillBlocks(low, {500, 110, 8}, "stone"), (int64_t) -1, "a fill past the loaded chunks");
            same(world.fillBlocks({8, -5000, 8}, high, "stone"), (int64_t) -1, "a fill below the world");

            using falcon::CloneMode;
            require(!world.cloneBlocks(low, high, {9, 110, 9})
                            && world.cloneBlocks(low, high, {9, 110, 9}, CloneMode::Force),
                    "the overlapping copies");
            same(world.fillBlocks({8, 110, 8}, {11, 112, 11}, "air"), (int64_t) 48, "the cleared blocks");
            same(world.fillBlocks(low, high, "stone"), (int64_t) 27, "the blocks filled again");
            require(world.cloneBlocks(low, high, {12, 110, 12}, CloneMode::Move, stone)
                            && world.blocks(low, high, stone).empty()
                            && world.blocks({12, 110, 12}, {14, 112, 14}, stone).size() == 27,
                    "the move");
            require(!world.cloneBlocks(low, high, {20, 110, 20}, (CloneMode) 3), "a way to clone that does not exist");
        }

        void structures(Server &server) {
            const Level world = server.world();
            require(world.setBlock({8, 110, 8}, "gold_block") && world.setBlock({9, 110, 8}, "stone"), "the blocks");
            require(world.saveStructure("surface:pair", {8, 110, 8}, {9, 110, 8})
                            && !world.saveStructure("surface:pair", {8, 110, 8}, {9, 110, 8})
                            && !world.saveStructure("a:b:c", {8, 110, 8}, {9, 110, 8})
                            && !world.saveStructure("surface:big", {0, 110, 0}, {100, 110, 0}),
                    "the structures saved");
            require(falcon::Server::structures() == std::vector<std::string>{"surface:pair"}, "the structures listed");
            require(world.placeStructure("surface:pair", {4, 110, 4})
                            && server.blockAt(Vector3i(4, 110, 4)) == "minecraft:gold_block"
                            && server.blockAt(Vector3i(5, 110, 4)) == "minecraft:stone",
                    "the structure was not placed");
            require(world.placeStructure("surface:pair", {4, 112, 4}, 2)
                            && server.blockAt(Vector3i(5, 112, 4)) == "minecraft:gold_block"
                            && server.blockAt(Vector3i(4, 112, 4)) == "minecraft:stone",
                    "the turned structure");
            require(world.placeStructure("surface:pair", {4, 114, 4}, 0, falcon::Mirror::None, true, 0)
                            && server.blockAt(Vector3i(4, 114, 4)) == "minecraft:air",
                    "a structure of no integrity has blocks");
            require(!world.placeStructure("surface:pair", {4, 110, 4}, 4)
                            && !world.placeStructure("surface:none", {4, 110, 4})
                            && !world.placeStructure("surface:pair", {4, 9999, 4})
                            && !world.placeStructure("surface:pair", {4, 110, 4}, 0, falcon::Mirror::None, true, 2),
                    "a structure that cannot be was placed");
            require(falcon::Server::deleteStructure("surface:pair") && !falcon::Server::deleteStructure("surface:pair")
                            && falcon::Server::structures().empty(),
                    "the structure stayed");

            McStructure single(Vector3i(1, 1, 1));
            const BlockState gold("minecraft:gold_block");
            single.setBlock(Vector3i(), &gold);
            const std::string file = single.serialize();
            const std::vector<uint8_t> bytes(file.begin(), file.end());
            require(world.importStructure("surface:file", bytes) && !world.importStructure("surface:file", bytes)
                            && !world.importStructure("surface:broken", {1, 2, 3}),
                    "the files imported");
            require(world.placeStructure("surface:file", {2, 110, 12})
                            && server.blockAt(Vector3i(2, 110, 12)) == "minecraft:gold_block",
                    "the imported structure");
            require(world.deleteStructure("surface:file") && !world.deleteStructure("surface:file"), "the file stayed");
        }

        void tickingAreas(Server &server) {
            const Level world = server.world();
            require(world.addTickingArea("farm", {0, 0, 0}, {31, 0, 31})
                            && !world.addTickingArea("farm", {0, 0, 0}, {1, 0, 1})
                            && !world.addTickingArea("", {0, 0, 0}, {1, 0, 1})
                            && !world.addTickingArea("huge", {0, 0, 0}, {4000, 0, 4000}),
                    "the areas added");
            require(world.tickingAreas() == std::vector<std::string>{"farm"}
                            && falcon::Server::level(falcon::Dimension::Nether)->tickingAreas().empty(),
                    "the areas listed");
            require(world.removeTickingArea("farm") && !world.removeTickingArea("farm") && world.tickingAreas().empty(),
                    "the area stayed");
        }

        void loot(Server &server) {
            const auto dungeon = falcon::Server::lootFromTable("loot_tables/chests/simple_dungeon");
            require(!dungeon.empty() && !dungeon[0].isEmpty(), "the dungeon rolled nothing");
            require(falcon::Server::lootFromTable("no/table").empty(), "an unknown table rolled");
            require(falcon::Server::lootFromEntityType("no_such_entity").empty(), "an unknown entity rolled");
            bool leather = false;
            for (int roll = 0; roll < 50; ++roll) {
                for (const falcon::Item &item: falcon::Server::lootFromEntityType("cow"))
                    leather = leather || item.identifier() == "minecraft:leather"
                              || item.identifier() == "minecraft:beef";
            }
            require(leather, "a cow rolled neither leather nor beef");

            const Level world = server.world();
            const falcon::Item pickaxe = *falcon::Item::create("iron_pickaxe");
            require(world.blockLoot({5, 99, 5}).empty(), "stone dropped for a bare hand");
            const auto stone = world.blockLoot({5, 99, 5}, &pickaxe);
            require(stone.size() == 1 && stone[0].identifier() == "minecraft:cobblestone" && stone[0].count() == 1,
                    "stone for a pickaxe");
            require(server.blockAt(Vector3i(5, 99, 5)) == "minecraft:stone" && world.blockLoot({5000, 99, 5}).empty(),
                    "asking broke the block, or a block in no chunk dropped");
        }
    }

    std::vector<Case> worldCases() {
        return {{"blocks", &blocks},
                {"chunks", &chunks},
                {"time-and-weather", &timeAndWeather},
                {"explosions-and-lightning", &explosionsAndLightning},
                {"block-entities", &blockEntities},
                {"rules-and-biomes", &rulesAndBiomes},
                {"rays", &rays},
                {"queries", &queries},
                {"regions", &regions},
                {"structures", &structures},
                {"ticking-areas", &tickingAreas},
                {"loot", &loot}};
    }
}

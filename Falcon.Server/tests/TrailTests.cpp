#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/Component/MobTrail.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    using Trail = EntityDefinitions::Trail;

    const int32_t FLOOR_Y = 63;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState block(const char *identifier) {
        return VanillaBlocks::fromIdentifier(identifier)->toBlockState();
    }

    bool contains(const std::vector<Vector3i> &positions, int32_t x, int32_t y, int32_t z) {
        return std::find(positions.begin(), positions.end(), Vector3i(x, y, z)) != positions.end();
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Trail", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();

        Arena() {
            for (int32_t x = -2; x <= 1; ++x) {
                for (int32_t z = -2; z <= 1; ++z) {
                    // an existing chunk wins the insert: the opened world may have generated one already
                    mLevel.dropChunk(x, z);
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
            fill(-16, FLOOR_Y, -16, 15, FLOOR_Y, 15, block("minecraft:stone"));
        }

        void fill(int32_t minX, int32_t minY, int32_t minZ, int32_t maxX, int32_t maxY, int32_t maxZ,
                  const BlockState &state) {
            for (int32_t x = minX; x <= maxX; ++x) {
                for (int32_t y = minY; y <= maxY; ++y) {
                    for (int32_t z = minZ; z <= maxZ; ++z)
                        mLevel.setBlockState(x, y, z, state);
                }
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position));
            require(mob != nullptr, std::string(identifier) + " spawns");
            mob->startDefinition(mOwner);
            mob->setOnGround(true);
            return *mob;
        }

        int32_t count(int32_t y, const std::string &name) {
            int32_t total = 0;
            for (int32_t x = -16; x < 16; ++x) {
                for (int32_t z = -16; z < 16; ++z)
                    total += mLevel.getBlockState(x, y, z).mName == name ? 1 : 0;
            }
            return total;
        }
    };

    // the shapes of the positions, before the conditions
    void checkShapes() {
        Trail corners;
        const std::vector<Vector3i> feet = MobTrail::positionsOf(corners, Vector3f(0.1f, 64.0f, 0.1f), Vector3f());
        require(feet.size() == 4, "corners give four positions");
        require(contains(feet, -1, 64, -1) && contains(feet, 0, 64, -1) && contains(feet, -1, 64, 0)
                        && contains(feet, 0, 64, 0),
                "without an extent the corners are a quarter block around the feet");

        Trail wide;
        wide.mExtent = 2;
        const std::vector<Vector3i> far = MobTrail::positionsOf(wide, Vector3f(0.5f, 64.0f, 0.5f), Vector3f());
        require(contains(far, -2, 64, -2) && contains(far, 2, 64, 2), "an extent spreads the corners");

        Trail square;
        square.mShape = Trail::Shape::Square;
        square.mExtent = 1;
        square.mOffset = Vector3f(0.0f, -1.0f, 0.0f);
        const std::vector<Vector3i> box = MobTrail::positionsOf(square, Vector3f(0.5f, 64.0f, 0.5f), Vector3f());
        require(box.size() == 9 && contains(box, -1, 63, -1) && contains(box, 1, 63, 1),
                "a square of extent 1 is the 3 by 3 below the offset");

        Trail circle = square;
        circle.mShape = Trail::Shape::Circle;
        circle.mExtent = 3;
        const std::vector<Vector3i> disc = MobTrail::positionsOf(circle, Vector3f(0.5f, 64.0f, 0.5f), Vector3f());
        require(disc.size() == 25, "a circle of extent 3 keeps the 25 blocks strictly inside");
        require(contains(disc, 2, 63, 2) && !contains(disc, 3, 63, 0) && !contains(disc, 0, 63, -3),
                "the circle edge is left out");

        // x to the right, z ahead: facing south the right is west
        Trail ahead;
        ahead.mShape = Trail::Shape::Square;
        ahead.mOffset = Vector3f(1.0f, 0.0f, 2.0f);
        const std::vector<Vector3i> south = MobTrail::positionsOf(ahead, Vector3f(0.5f, 64.0f, 0.5f),
                                                                  Vector3f(0.0f, 0.0f, 0.0f));
        require(south.size() == 1 && south.front() == Vector3i(-1, 64, 2), "facing south the offset turns");
        const std::vector<Vector3i> east = MobTrail::positionsOf(ahead, Vector3f(0.5f, 64.0f, 0.5f),
                                                                 Vector3f(0.0f, -90.0f, 0.0f));
        require(east.size() == 1 && east.front() == Vector3i(2, 64, 1), "facing east the offset turns");
    }

    // the vanilla snow golem: corners of a quarter block, air only, the snow's own rule
    void checkSnowGolem() {
        Arena arena;
        MobActor &golem = arena.spawn("minecraft:snow_golem", Vector3f(0.5f, 64.0f, 0.5f));
        MobTrail trail;
        trail.tick(arena.mOwner, golem);
        require(arena.mLevel.getBlockState(0, 64, 0).mName == "minecraft:snow_layer", "the golem leaves snow");
        require(arena.count(64, "minecraft:snow_layer") == 1, "only the block of its feet");

        Arena griefless;
        griefless.mLevel.getGameRules().setFromString("mobgriefing", "false");
        MobActor &idle = griefless.spawn("minecraft:snow_golem", Vector3f(0.5f, 64.0f, 0.5f));
        MobTrail none;
        none.tick(griefless.mOwner, idle);
        require(griefless.count(64, "minecraft:snow_layer") == 0, "without mob griefing no snow");
    }

    void writePack(const std::filesystem::path &root, const char *identifier, const char *trail) {
        std::filesystem::create_directories(root / "entities");
        std::ofstream(root / "entities" / "trail.json")
                << R"({"format_version":"1.26.60","minecraft:entity":{"description":{"identifier":")" << identifier
                << R"("},"components":{"minecraft:trail":)" << trail << "}}}";
        BehaviorPack pack;
        pack.mPath = root.string();
        EntityDefinitions::loadPacks({pack});
    }

    // spawn_offset and spawn_filter of the definitions before 1.26.70
    void checkOlderFormat(const std::filesystem::path &directory) {
        writePack(directory / "older", "minecraft:snow_golem",
                  R"({"block_type":"minecraft:snow_layer","spawn_offset":[0,0,2],
                      "spawn_filter":{"test":"is_temperature_value","operator":"<","value":0.81}})");
        {
            Arena arena;
            MobActor &golem = arena.spawn("minecraft:snow_golem", Vector3f(0.5f, 64.0f, 0.5f));
            golem.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
            MobTrail trail;
            trail.tick(arena.mOwner, golem);
            require(arena.mLevel.getBlockState(0, 64, 2).mName == "minecraft:snow_layer", "spawn_offset is read");
            require(arena.count(64, "minecraft:snow_layer") == 1, "the older trail keeps the corners");
        }

        writePack(directory / "filtered", "minecraft:snow_golem",
                  R"({"block_type":"minecraft:snow_layer","spawn_filter":{"test":"is_riding"}})");
        {
            Arena arena;
            MobActor &golem = arena.spawn("minecraft:snow_golem", Vector3f(0.5f, 64.0f, 0.5f));
            MobTrail trail;
            trail.tick(arena.mOwner, golem);
            require(arena.count(64, "minecraft:snow_layer") == 0, "spawn_filter is read");
        }
        EntityDefinitions::loadPacks({});
    }

    // water sources under air turn to ice, only after a move to another block or a landing
    void checkConditions(const std::filesystem::path &directory) {
        writePack(directory / "conditions", "minecraft:snow_golem",
                  R"({"block_type":"minecraft:packed_ice","shape":"square","extent":1,"offset":[0,-1,0],
                      "placement_checks":"standard","place_only_on_block_position_change":true,
                      "placement_conditions":[
                          {"y_offset":0,"block_types":[{"name":"minecraft:water","states":{"liquid_depth":0}}]},
                          {"y_offset":1,"block_types":["minecraft:air"]}]})");
        Arena arena;
        arena.fill(-4, FLOOR_Y, -4, 4, FLOOR_Y, 4, block("minecraft:water"));
        Tag flowing = Tag::ofCompound();
        flowing.putInt("liquid_depth", 3);
        arena.mLevel.setBlockState(1, FLOOR_Y, 1, BlockState("minecraft:water", flowing));
        arena.mLevel.setBlockState(-1, FLOOR_Y + 1, -1, block("minecraft:stone"));

        MobActor &walker = arena.spawn("minecraft:snow_golem", Vector3f(0.5f, 64.0f, 0.5f));
        MobTrail trail;
        trail.tick(arena.mOwner, walker);
        require(arena.count(FLOOR_Y, "minecraft:packed_ice") == 7, "the sources under air freeze, the rest stays");
        require(arena.mLevel.getBlockState(1, FLOOR_Y, 1).mName == "minecraft:water", "flowing water stays");
        require(arena.mLevel.getBlockState(-1, FLOOR_Y, -1).mName == "minecraft:water", "a covered source stays");

        arena.fill(-4, FLOOR_Y, -4, 4, FLOOR_Y, 4, block("minecraft:water"));
        trail.tick(arena.mOwner, walker);
        require(arena.count(FLOOR_Y, "minecraft:packed_ice") == 0, "standing still places nothing");

        walker.setPosition(Vector3f(2.5f, 64.0f, 0.5f));
        trail.tick(arena.mOwner, walker);
        require(arena.mLevel.getBlockState(3, FLOOR_Y, 0).mName == "minecraft:packed_ice",
                "a move to another block places again");

        arena.fill(-4, FLOOR_Y, -4, 4, FLOOR_Y, 4, block("minecraft:water"));
        walker.setOnGround(false);
        trail.tick(arena.mOwner, walker);
        walker.setOnGround(true);
        trail.tick(arena.mOwner, walker);
        require(arena.mLevel.getBlockState(3, FLOOR_Y, 0).mName == "minecraft:packed_ice", "a landing places again");

        // standard checks keep a solid block out of an actor
        arena.fill(-4, FLOOR_Y, -4, 4, FLOOR_Y, 4, block("minecraft:water"));
        MobActor &swimmer = arena.spawn("minecraft:cod", Vector3f(-2.5f, (float) FLOOR_Y, 0.5f));
        walker.setPosition(Vector3f(-2.5f, 64.0f, 0.5f));
        trail.tick(arena.mOwner, walker);
        require(arena.mLevel.getBlockState(-3, FLOOR_Y, 0).mName == "minecraft:water", "the fish keeps its water");
        require(arena.mLevel.getBlockState(-2, FLOOR_Y, 0).mName == "minecraft:packed_ice",
                "the blocks around the fish freeze");
        (void) swimmer;
        EntityDefinitions::loadPacks({});
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-trail-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        checkShapes();
        checkSnowGolem();
        checkOlderFormat(directory);
        checkConditions(directory);
        std::cout << "Trail checks passed" << std::endl;
    } catch (const std::exception &exception) {
        std::cout << "Trail check failed: " << exception.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

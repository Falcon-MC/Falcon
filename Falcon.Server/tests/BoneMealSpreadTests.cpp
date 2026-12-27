#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const char *const STATE_FACES = "multi_face_direction_bits";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    int bitCount(int bits) {
        int count = 0;
        for (; bits != 0; bits &= bits - 1)
            ++count;
        return count;
    }

    struct Arena {
        ServerNetworkHandler mOwner{"BoneMealSpread", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Arena() {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        }

        void set(int32_t x, int32_t y, int32_t z, const BlockState &state) {
            mLevel.setBlockState(x, y, z, state);
        }

        bool fertilize(const Vector3i &position) {
            const BlockState state = mLevel.getBlockState(position.x, position.y, position.z);
            return VanillaBlocks::fromState(state)->onFertilized(mOwner, mLevel, position, state);
        }

        // as from a dispenser, or with the super fertilizer that never fails
        bool feed(const Vector3i &position, bool rapid = false) {
            const BlockState state = at(position);
            return VanillaBlocks::fromState(state)->onFertilizedBy(mOwner, mLevel, position, state, nullptr, rapid);
        }

        BlockState at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z);
        }

        int count(const std::string &name) {
            int found = 0;
            for (int32_t x = 0; x < 16; ++x)
                for (int32_t y = 60; y < 90; ++y)
                    for (int32_t z = 0; z < 16; ++z)
                        found += mLevel.getBlockState(x, y, z).mName == name ? 1 : 0;
            return found;
        }

        void floor(const BlockState &ground) {
            for (int32_t x = 0; x < 16; ++x)
                for (int32_t z = 0; z < 16; ++z)
                    set(x, 69, z, ground);
        }

        int lichenFaces() {
            int faces = 0;
            for (int32_t x = 4; x <= 12; ++x)
                for (int32_t y = 66; y <= 74; ++y)
                    for (int32_t z = 4; z <= 12; ++z) {
                        const BlockState state = mLevel.getBlockState(x, y, z);
                        if (state.mName == BlockNames::GLOW_LICHEN)
                            faces += bitCount(state.mStates.getInt(STATE_FACES, 0));
                    }
            return faces;
        }
    };

    BlockState lichen(int bits) {
        BlockState state = VanillaBlocks::GLOW_LICHEN().toBlockState();
        state.mStates.putInt(STATE_FACES, bits);
        return state;
    }

    // each bone meal grows exactly one face on a stone floor
    void lichenSpreads() {
        Arena arena;
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        for (int32_t x = 4; x <= 12; ++x)
            for (int32_t z = 4; z <= 12; ++z)
                arena.set(x, 69, z, stone);
        const Vector3i position(8, 70, 8);
        arena.set(position.x, position.y, position.z,
                  lichen(PlacementOrientation::multiFaceBit(PlacementOrientation::FACE_DOWN)));

        for (int use = 1; use <= 3; ++use) {
            require(arena.fertilize(position), "bone meal did not take on glow lichen");
            require(arena.lichenFaces() == 1 + use, "bone meal grew " + std::to_string(arena.lichenFaces() - 1)
                                                            + " faces after " + std::to_string(use) + " uses");
        }
    }

    // a lichen on every face inside a solid stone cube has nowhere to go, not even around a corner: the bone meal
    // is kept
    void lichenBoxedIn() {
        Arena arena;
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const Vector3i position(8, 70, 8);
        for (int32_t x = -1; x <= 1; ++x)
            for (int32_t y = -1; y <= 1; ++y)
                for (int32_t z = -1; z <= 1; ++z)
                    arena.set(position.x + x, position.y + y, position.z + z, stone);
        arena.set(position.x, position.y, position.z, lichen(63));
        require(!arena.fertilize(position), "a boxed-in lichen took the bone meal");
    }

    // a pickle on coral grows to four and seeds the watered coral around it; off coral or dead it takes nothing
    void seaPickles() {
        Arena arena;
        const BlockState coral = VanillaBlocks::BRAIN_CORAL_BLOCK().toBlockState();
        const BlockState water = VanillaBlocks::WATER().toBlockState();
        for (int32_t x = 4; x <= 12; ++x)
            for (int32_t z = 4; z <= 12; ++z) {
                arena.set(x, 69, z, coral);
                arena.set(x, 70, z, water);
            }
        const Vector3i position(8, 70, 8);
        BlockState pickle = VanillaBlocks::SEA_PICKLE().toBlockState();
        arena.set(position.x, position.y, position.z, pickle);
        arena.mLevel.setBlockStateAtLayer(position.x, position.y, position.z, 1, water);

        for (int use = 0; use < 8; ++use)
            require(arena.fertilize(position), "bone meal did not take on a pickle on coral");
        require(arena.mLevel.getBlockState(position.x, position.y, position.z).mStates.getInt("cluster_count", 0) == 3,
                "the bone mealed pickle is not four");

        int seeded = 0;
        for (int32_t x = 4; x <= 12; ++x)
            for (int32_t z = 4; z <= 12; ++z) {
                if (Vector3i(x, 70, z) == position
                    || arena.mLevel.getBlockState(x, 70, z).mName != BlockNames::SEA_PICKLE)
                    continue;
                ++seeded;
                require(std::abs(x - position.x) + std::abs(z - position.z) <= 2, "a pickle was seeded out of reach");
                require(arena.mLevel.getBlockStateAtLayer(x, 70, z, 1).mName == water.mName,
                        "a seeded pickle lost its water");
            }
        require(seeded > 0, "eight bone meals seeded no pickle");

        const Vector3i dry(12, 70, 12);
        arena.set(dry.x, 69, dry.z, VanillaBlocks::STONE().toBlockState());
        arena.set(dry.x, dry.y, dry.z, pickle);
        require(!arena.fertilize(dry), "a pickle off coral took the bone meal");

        pickle.mStates.putBool("dead_bit", true);
        arena.set(4, 70, 4, pickle);
        require(!arena.fertilize(Vector3i(4, 70, 4)), "a dead pickle took the bone meal");
    }

    BlockState named(const char *identifier) {
        const Block *block = VanillaBlocks::fromIdentifier(identifier);
        require(block != nullptr, std::string("no block ") + identifier);
        return block->toBlockState();
    }

    // each plant grows its own way, then keeps the bone meal once it has nothing left to grow
    void plantsGrow() {
        Arena arena;
        arena.floor(named("minecraft:grass_block"));

        const Vector3i cane(2, 70, 2);
        arena.set(cane.x - 1, cane.y - 1, cane.z, named("minecraft:water"));
        arena.set(cane.x, cane.y, cane.z, named("minecraft:reeds"));
        require(arena.feed(cane) && arena.count("minecraft:reeds") == 3, "sugar cane did not grow to three blocks");
        require(!arena.feed(cane), "full sugar cane took the bone meal");

        const Vector3i bamboo(5, 70, 2);
        arena.set(bamboo.x, bamboo.y, bamboo.z, named("minecraft:bamboo"));
        int stalk = 1;
        while (arena.feed(bamboo)) {
            ++stalk;
            require(arena.count("minecraft:bamboo") == stalk, "bamboo did not grow by one block");
            require(stalk <= 16, "bamboo grew past sixteen blocks");
        }
        require(stalk >= 12, "bamboo stopped at " + std::to_string(stalk) + " blocks");

        const Vector3i pod(8, 70, 2);
        arena.set(pod.x, pod.y, pod.z + 1, named("minecraft:jungle_log"));
        BlockState cocoa = named("minecraft:cocoa");
        cocoa.mStates.putInt("direction", 0);
        arena.set(pod.x, pod.y, pod.z, cocoa);
        require(arena.feed(pod) && arena.feed(pod) && arena.at(pod).mStates.getInt("age", 0) == 2,
                "cocoa did not ripen in two uses");
        require(!arena.feed(pod), "ripe cocoa took the bone meal");

        const Vector3i petals(11, 70, 2);
        arena.set(petals.x, petals.y, petals.z, named("minecraft:pink_petals"));
        for (int growth = 1; growth <= 3; ++growth)
            require(arena.feed(petals) && arena.at(petals).mStates.getInt("growth", 0) == growth,
                    "petals did not add up");
        require(arena.feed(petals) && arena.at(petals).mStates.getInt("growth", 0) == 3,
                "a full bed of petals did not give one more");

        const Vector3i grass(2, 70, 6);
        arena.set(grass.x, grass.y, grass.z, named("minecraft:short_grass"));
        require(arena.feed(grass) && arena.at(grass).mName == "minecraft:tall_grass"
                        && arena.at(Vector3i(2, 71, 6)).mStates.getByte("upper_block_bit", 0) == 1,
                "short grass did not become tall grass");
        require(!arena.feed(grass), "tall grass took the bone meal");

        const Vector3i vine(5, 75, 6);
        arena.set(vine.x, vine.y + 1, vine.z, named("minecraft:netherrack"));
        arena.set(vine.x, vine.y, vine.z, named("minecraft:weeping_vines"));
        require(arena.feed(vine) && arena.at(Vector3i(5, 74, 6)).mName == "minecraft:weeping_vines",
                "weeping vines did not grow down");

        const Vector3i leaves(8, 75, 6);
        const Vector3i propagule(8, 74, 6);
        arena.set(leaves.x, leaves.y, leaves.z, named("minecraft:mangrove_leaves"));
        require(arena.feed(leaves) && arena.at(propagule).mStates.getByte("hanging", 0) == 1,
                "mangrove leaves did not hang a propagule");
        for (int stage = 1; stage <= 4; ++stage)
            require(arena.feed(propagule) && arena.at(propagule).mStates.getInt("propagule_stage", 0) == stage,
                    "a hanging propagule did not ripen");
        require(!arena.feed(propagule), "a ripe propagule took the bone meal");

        const Vector3i flower(11, 70, 10);
        arena.set(flower.x, flower.y, flower.z, named("minecraft:allium"));
        for (int use = 0; use < 4; ++use)
            arena.feed(flower);
        require(arena.count("minecraft:allium") > 1, "an allium did not spread on the grass");
    }

    // with the super fertilizer nothing is left to chance
    void plantsBecomeTrees() {
        struct Case {
            const char *mPlant;
            const char *mGround;
            const char *mGrown;
        };
        const Case cases[] = {{"minecraft:red_mushroom", "minecraft:mycelium", "minecraft:red_mushroom_block"},
                              {"minecraft:brown_mushroom", "minecraft:podzol", "minecraft:brown_mushroom_block"},
                              {"minecraft:azalea", "minecraft:grass_block", "minecraft:oak_log"},
                              {"minecraft:crimson_fungus", "minecraft:crimson_nylium", "minecraft:crimson_stem"}};
        const Vector3i position(8, 70, 8);
        for (const Case &entry: cases) {
            Arena arena;
            arena.floor(named(entry.mGround));
            arena.set(position.x, position.y, position.z, named(entry.mPlant));
            require(arena.feed(position, true) && arena.at(position).mName != entry.mPlant
                            && arena.count(entry.mGrown) > 0,
                    std::string(entry.mPlant) + " did not grow");
        }

        Arena arena;
        arena.floor(named("minecraft:stone"));
        arena.set(position.x, 69, position.z, named("minecraft:moss_block"));
        require(arena.feed(Vector3i(position.x, 69, position.z)) && arena.count("minecraft:moss_block") > 1,
                "moss did not spread over the stone");
        arena.set(position.x, 70, position.z, named("minecraft:stone"));
        require(!arena.feed(Vector3i(position.x, 69, position.z)), "covered moss took the bone meal");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-bone-meal-spread-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        lichenSpreads();
        lichenBoxedIn();
        seaPickles();
        plantsGrow();
        plantsBecomeTrees();
        std::cout << "bone meal spread checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}

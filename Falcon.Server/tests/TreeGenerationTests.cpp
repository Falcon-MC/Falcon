#include "Core/Debug/BedrockLog.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "World/Level/Block/SaplingBlock.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/VanillaItems.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldTreePlacer.h"

#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    using Tree = OverworldTreePlacer;

    const int32_t GROUND = 64;

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // roofed_tree_feature and roofed_tree_with_vines_feature of the 1.26.61 behavior packs
    const Tree::Acacia ROOFED = {2, 6, {3, 2}, 3,    {0, 4}, {0, 3}, {0, 0}, false, {2, 5}, {1, 1},
                                 1, 3, 2,      true, 0,      0,      4,      2,     2,      3};
    const Tree::Definition ROOFED_TREE = {"minecraft:roofed_tree_feature",
                                          Tree::Trunk::Acacia,
                                          &VanillaBlocks::DARK_OAK_LOG,
                                          {0, 0},
                                          {0, 0},
                                          Tree::Canopy::Roofed,
                                          &VanillaBlocks::DARK_OAK_LEAVES,
                                          {0, 0},
                                          {0, 0},
                                          {0, 0},
                                          0,
                                          0.0f,
                                          false};
    const Tree::Definition ROOFED_WITH_VINES = {"minecraft:roofed_tree_with_vines_feature",
                                                Tree::Trunk::Acacia,
                                                &VanillaBlocks::DARK_OAK_LOG,
                                                {0, 0},
                                                {0, 0},
                                                Tree::Canopy::Roofed,
                                                &VanillaBlocks::DARK_OAK_LEAVES,
                                                {0, 0},
                                                {0, 0},
                                                {0, 0},
                                                0,
                                                0.0f,
                                                false,
                                                0,
                                                1,
                                                0,
                                                0,
                                                0,
                                                false,
                                                true};

    // jungle_bush_feature, jungle_tree_feature and mega_jungle_tree_feature of the 1.26.61 features
    const Tree::SimpleCanopy BUSH_CANOPY = {-1, 1, 0, 1.0f, {{1, 2}, {1, 2}, {1, 2}}};
    const Tree::Definition JUNGLE_BUSH = {"minecraft:jungle_bush_feature",
                                          Tree::Trunk::Simple,
                                          &VanillaBlocks::JUNGLE_LOG,
                                          {1, 1},
                                          {0, 0},
                                          Tree::Canopy::Simple,
                                          &VanillaBlocks::OAK_LEAVES,
                                          {0, 0},
                                          {0, 0},
                                          {0, 0},
                                          0,
                                          0.0f,
                                          false,
                                          0,
                                          0,
                                          0,
                                          0,
                                          0,
                                          false,
                                          false,
                                          &BUSH_CANOPY};
    const Tree::Definition JUNGLE_TREE = {"minecraft:jungle_tree_feature",
                                          Tree::Trunk::Simple,
                                          &VanillaBlocks::JUNGLE_LOG,
                                          {4, 11},
                                          {0, 0},
                                          Tree::Canopy::Simple,
                                          &VanillaBlocks::JUNGLE_LEAVES,
                                          {0, 0},
                                          {0, 0},
                                          {0, 0},
                                          0,
                                          33.33f,
                                          false,
                                          0,
                                          1,
                                          1,
                                          4,
                                          4};
    const Tree::Mega MEGA_JUNGLE = {2,
                                    10,
                                    {3, 20},
                                    {0, 0},
                                    0,
                                    0.0f,
                                    0,
                                    &VanillaBlocks::DIRT,
                                    0,
                                    0,
                                    {{3, 3}, 2, 2, false},
                                    5,
                                    0.5f,
                                    {2, 6},
                                    0.5f,
                                    1.0f,
                                    {{2, 4}, 1, 0, true},
                                    1,
                                    3};
    const Tree::Definition MEGA_JUNGLE_TREE = {"minecraft:mega_jungle_tree_feature",
                                               Tree::Trunk::Mega,
                                               &VanillaBlocks::JUNGLE_LOG,
                                               {0, 0},
                                               {0, 0},
                                               Tree::Canopy::Mega,
                                               &VanillaBlocks::JUNGLE_LEAVES,
                                               {0, 0},
                                               {0, 0},
                                               {0, 0},
                                               0,
                                               0.0f,
                                               false};

    // savanna_tree_feature of the 1.26.61 features
    const Tree::Acacia SAVANNA = {1, 5, {3, 3}, 0, {1, 5}, {1, 4}, {0, 0}, true, {1, 4}, {1, 3}, 1,
                                  1, 2, true,   0, 0,      0,      0,      0,    0,      3};
    const Tree::Definition SAVANNA_TREE = {"minecraft:savanna_tree_feature",
                                           Tree::Trunk::Acacia,
                                           &VanillaBlocks::ACACIA_LOG,
                                           {0, 0},
                                           {0, 0},
                                           Tree::Canopy::Acacia,
                                           &VanillaBlocks::ACACIA_LEAVES,
                                           {0, 0},
                                           {0, 0},
                                           {0, 0},
                                           0,
                                           0.0f,
                                           false};

    // mangrove_tree_feature of the 1.26.61 features
    const Tree::Mangrove MANGROVE = {8, 15, {1, 4}, 1, 2, 2, 1, 4, {0, 1}, {1, 4}, {2, 2}, {3, 3}, 70, 1, 4, 4, 1, 4};
    const Tree::Definition MANGROVE_TREE = [] {
        Tree::Definition tree = {"minecraft:mangrove_tree_feature",
                                 Tree::Trunk::Mangrove,
                                 &VanillaBlocks::MANGROVE_LOG,
                                 {0, 0},
                                 {0, 0},
                                 Tree::Canopy::Mangrove,
                                 &VanillaBlocks::MANGROVE_LEAVES,
                                 {0, 0},
                                 {0, 0},
                                 {0, 0},
                                 0,
                                 0.0f,
                                 false};
        tree.mMangrove = &MANGROVE;
        return tree;
    }();

    // cherry_tree_feature of the 1.26.61 features
    const Tree::Cherry CHERRY = {7,      {1},    {10, 10, 10}, {-4, -3}, {-1, 0},  {2, 4},
                                 {5, 5}, {4, 4}, 25.0f,        50.0f,    16.6666f, 33.3333f};
    const Tree::Definition CHERRY_TREE = [] {
        Tree::Definition tree = {"minecraft:cherry_tree_feature",
                                 Tree::Trunk::Cherry,
                                 &VanillaBlocks::CHERRY_LOG,
                                 {0, 0},
                                 {0, 0},
                                 Tree::Canopy::Cherry,
                                 &VanillaBlocks::CHERRY_LEAVES,
                                 {0, 0},
                                 {0, 0},
                                 {0, 0},
                                 0,
                                 0.0f,
                                 false};
        tree.mCherry = &CHERRY;
        return tree;
    }();

    // grass on dirt over the 3x3 chunks around the origin chunk
    std::unique_ptr<Level> flatLevel() {
        std::unique_ptr<Level> level(new Level("TreeGeneration", 1, 42, DimensionType::Overworld));
        const BlockState dirt = VanillaBlocks::DIRT().toBlockState();
        const BlockState grass = VanillaBlocks::GRASS_BLOCK().toBlockState();
        for (int32_t chunkX = -1; chunkX <= 1; chunkX++) {
            for (int32_t chunkZ = -1; chunkZ <= 1; chunkZ++) {
                LevelChunk chunk(chunkX, chunkZ);
                for (int32_t x = 0; x < 16; x++) {
                    for (int32_t z = 0; z < 16; z++) {
                        for (int32_t y = GROUND - 3; y < GROUND; y++)
                            chunk.setBlock(x, y, z, dirt);
                        chunk.setBlock(x, GROUND, z, grass);
                    }
                }
                level->insertChunk(std::move(chunk));
            }
        }
        return level;
    }

    bool is(BlockManager &blocks, int32_t x, int32_t y, int32_t z, Block (*block)()) {
        return blocks.getBlockAt(x, y, z).mName == block().getIdentifier();
    }

    int32_t trunkHeight(BlockManager &blocks, int32_t x, int32_t z) {
        int32_t height = 0;
        while (is(blocks, x, GROUND + 1 + height, z, &VanillaBlocks::DARK_OAK_LOG))
            height++;
        return height;
    }

    int32_t logHeight(BlockManager &blocks, int32_t x, int32_t z, Block (*log)()) {
        int32_t height = 0;
        while (is(blocks, x, GROUND + 1 + height, z, log))
            height++;
        return height;
    }

    void jungleBush() {
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            require(Tree::place(blocks, JUNGLE_BUSH, nullptr, nullptr, nullptr, 4, GROUND + 1, 4, random, {}),
                    "the bush grows on grass");
            require(logHeight(blocks, 4, 4, &VanillaBlocks::JUNGLE_LOG) == 1, "the bush is a single log");
            require(is(blocks, 4, GROUND, 4, &VanillaBlocks::DIRT), "the grass under the log turns to dirt");

            // oak leaves of radius 2 around the log, 1 above it and 0 on top, a corner kept one time in two
            const auto leaf = [&](int32_t x, int32_t y, int32_t z) {
                return is(blocks, 4 + x, GROUND + 1 + y, 4 + z, &VanillaBlocks::OAK_LEAVES);
            };
            require(leaf(2, 0, 0) && leaf(-2, 0, 1) && leaf(0, 0, -2) && leaf(1, 1, 0) && leaf(0, 1, -1),
                    "the layers reach 2 then 1 without their corners");
            require(!leaf(3, 0, 0) && !leaf(2, 1, 0) && !leaf(1, 2, 0) && !leaf(0, 3, 0),
                    "nothing past each layer's radius or above the top");
        }
    }

    void jungleTreeHandsOnTop() {
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            int32_t placedAt[3] = {0, 0, 0};
            require(Tree::place(blocks, JUNGLE_TREE, nullptr, nullptr, nullptr, 4, GROUND + 1, 4, random, {}, placedAt),
                    "the jungle tree grows on grass");

            const int32_t height = logHeight(blocks, 4, 4, &VanillaBlocks::JUNGLE_LOG);
            require(height >= 4 && height <= 10, "the trunk is 4 plus up to 6 tall");
            require(placedAt[0] == 4 && placedAt[2] == 4 && placedAt[1] == GROUND + 1 + height,
                    "the cocoa scatter starts one above the last log");
        }
    }

    void megaJungle() {
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            require(Tree::place(blocks, MEGA_JUNGLE_TREE, nullptr, &MEGA_JUNGLE, nullptr, 4, GROUND + 1, 4, random, {}),
                    "the mega jungle tree grows on grass");

            // a 2x2 trunk up to two below the top, then one log on the first corner
            const int32_t height = logHeight(blocks, 4, 4, &VanillaBlocks::JUNGLE_LOG);
            require(height >= 10 && height <= 31, "the trunk is 10 plus up to 2 plus up to 19 tall");
            for (int32_t offsetX = 0; offsetX < 2; offsetX++) {
                for (int32_t offsetZ = 0; offsetZ < 2; offsetZ++) {
                    require(is(blocks, 4 + offsetX, GROUND, 4 + offsetZ, &VanillaBlocks::DIRT),
                            "the grass under the trunk turns to dirt");
                    require(is(blocks, 4 + offsetX, GROUND + height - 1, 4 + offsetZ, &VanillaBlocks::JUNGLE_LOG),
                            "the trunk is full up to two below the top");
                }
            }
            require(!is(blocks, 5, GROUND + height, 5, &VanillaBlocks::JUNGLE_LOG), "only one corner tops the trunk");

            // the top layer of the canopy spans the core plus 3 on each side, the one under it plus 4
            const int32_t top = GROUND + 1 + height;
            const auto leaf = [&](int32_t x, int32_t y, int32_t z) {
                return is(blocks, 4 + x, y, 4 + z, &VanillaBlocks::JUNGLE_LEAVES);
            };
            require(leaf(-3, top, 0) && leaf(4, top, 1) && !leaf(-4, top, 0) && !leaf(5, top, 0),
                    "the top layer has a radius of 3 around the 2x2 core");
            require(leaf(-4, top - 1, 0) && leaf(5, top - 1, 1) && !leaf(-5, top - 1, 0),
                    "the layer under it has a radius of 4");
        }
    }

    void savannaTree() {
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            require(Tree::place(blocks, SAVANNA_TREE, nullptr, nullptr, &SAVANNA, 8, GROUND + 1, 8, random, {}),
                    "the savanna tree grows on grass");
            require(is(blocks, 8, GROUND + 1, 8, &VanillaBlocks::ACACIA_LOG), "the trunk starts on its position");
            require(is(blocks, 8, GROUND, 8, &VanillaBlocks::DIRT), "the grass under the trunk turns to dirt");

            // the canopy of the highest log: a disc of 3 without corners holds at least 40 leaves, its top 9 more
            int32_t logs = 0;
            int32_t leaves = 0;
            for (int32_t y = GROUND + 1; y <= GROUND + 14; y++) {
                for (int32_t x = 0; x <= 16; x++) {
                    for (int32_t z = 0; z <= 16; z++) {
                        logs += is(blocks, x, y, z, &VanillaBlocks::ACACIA_LOG) ? 1 : 0;
                        leaves += is(blocks, x, y, z, &VanillaBlocks::ACACIA_LEAVES) ? 1 : 0;
                    }
                }
            }
            require(logs >= 5 && logs <= 13, "the trunk is 5 plus up to 4 logs, the branch up to 3 more");
            require(leaves >= 49, "the canopy and the branch's leaves are all there");
        }
    }

    void mangroveTree() {
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            // two layers of mud for the roots to sink into
            for (int32_t x = -8; x <= 24; x++) {
                for (int32_t z = -8; z <= 24; z++) {
                    blocks.setBlockStateAt(x, GROUND, z, VanillaBlocks::MUD().toBlockState());
                    blocks.setBlockStateAt(x, GROUND - 1, z, VanillaBlocks::MUD().toBlockState());
                }
            }
            std::mt19937 random(seed);
            if (!Tree::place(blocks, MANGROVE_TREE, nullptr, nullptr, nullptr, 8, GROUND + 1, 8, random, {}))
                continue;

            int32_t trunkY = GROUND + 1;
            while (!is(blocks, 8, trunkY, 8, &VanillaBlocks::MANGROVE_LOG) && trunkY < GROUND + 5)
                trunkY++;
            require(trunkY >= GROUND + 2 && trunkY <= GROUND + 4, "the trunk stands 1 to 3 above the position");
            require(is(blocks, 8, trunkY - 1, 8, &VanillaBlocks::MANGROVE_ROOTS), "a root holds the trunk");
            int32_t muddy = 0;
            int32_t leaves = 0;
            for (int32_t x = -4; x <= 20; x++) {
                for (int32_t z = -4; z <= 20; z++) {
                    for (int32_t y = GROUND - 1; y <= GROUND + 16; y++) {
                        muddy += is(blocks, x, y, z, &VanillaBlocks::MUDDY_MANGROVE_ROOTS) ? 1 : 0;
                        leaves += is(blocks, x, y, z, &VanillaBlocks::MANGROVE_LEAVES) ? 1 : 0;
                    }
                }
            }
            require(muddy > 0, "the roots turn the mud they reach into muddy roots");
            require(leaves >= 20, "the canopy spreads its leaves around the top");
            return;
        }
        throw std::runtime_error("no mangrove grew in 20 seeds");
    }

    void cherryTree() {
        int32_t grown = 0;
        for (uint32_t seed = 1; seed <= 20; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            if (!Tree::place(blocks, CHERRY_TREE, nullptr, nullptr, nullptr, 8, GROUND + 1, 8, random, {}))
                continue;
            grown++;

            require(is(blocks, 8, GROUND + 1, 8, &VanillaBlocks::CHERRY_LOG), "the trunk starts at the position");
            int32_t sideways = 0;
            int32_t leaves = 0;
            int32_t top = 0;
            for (int32_t x = -4; x <= 20; x++) {
                for (int32_t z = -4; z <= 20; z++) {
                    for (int32_t y = GROUND + 1; y <= GROUND + 20; y++) {
                        const BlockState &state = blocks.getBlockAt(x, y, z);
                        if (is(blocks, x, y, z, &VanillaBlocks::CHERRY_LOG)) {
                            top = std::max(top, y - GROUND - 1);
                            sideways += state.mStates.getString("pillar_axis", std::string()) != "y" ? 1 : 0;
                        }
                        leaves += is(blocks, x, y, z, &VanillaBlocks::CHERRY_LEAVES) ? 1 : 0;
                    }
                }
            }
            require(top <= 7, "no log rises past the top of an 8 high trunk");
            require(sideways >= 2, "each branch leaves the trunk lying along its direction");
            require(leaves >= 60, "every canopy spreads its rows of leaves");
        }
        require(grown >= 15, "a cherry grows on flat grass");
    }

    void roofedTrunk() {
        for (uint32_t seed = 1; seed <= 40; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            require(Tree::place(blocks, ROOFED_TREE, nullptr, nullptr, &ROOFED, 4, GROUND + 1, 4, random, {}),
                    "the roofed tree grows on grass");

            const int32_t height = trunkHeight(blocks, 4, 4);
            require(height >= 6 && height <= 9, "the trunk is 6 plus up to 2 plus up to 1 tall");
            for (int32_t offsetX = 0; offsetX < 2; offsetX++) {
                for (int32_t offsetZ = 0; offsetZ < 2; offsetZ++) {
                    require(trunkHeight(blocks, 4 + offsetX, 4 + offsetZ) == height,
                            "the trunk is a straight 2x2 when diagonal growth is off");
                    require(is(blocks, 4 + offsetX, GROUND, 4 + offsetZ, &VanillaBlocks::DIRT),
                            "the grass under the trunk turns to dirt");
                }
            }

            // every other log hangs from a branch beside the base, below the canopy
            const int32_t top = GROUND + height;
            for (int32_t x = -2; x <= 8; x++) {
                for (int32_t z = -2; z <= 8; z++) {
                    for (int32_t y = GROUND + 1; y <= top + 3; y++) {
                        if (!is(blocks, x, y, z, &VanillaBlocks::DARK_OAK_LOG)
                            || (x >= 4 && x <= 5 && z >= 4 && z <= 5))
                            continue;
                        require(x >= 3 && x <= 6 && z >= 3 && z <= 6, "branches hang on the ring around the trunk");
                        require(y < top && y >= top - 5, "branches hang 1 to 5 under the top log");
                    }
                }
            }
        }
    }

    void roofedCanopy() {
        for (uint32_t seed = 1; seed <= 40; seed++) {
            std::unique_ptr<Level> level = flatLevel();
            BlockManager blocks(*level);
            std::mt19937 random(seed);
            Tree::place(blocks, ROOFED_TREE, nullptr, nullptr, &ROOFED, 4, GROUND + 1, 4, random, {});

            // the canopy is centred on the last log, the corner of the top layer farthest from the base
            const int32_t topY = GROUND + trunkHeight(blocks, 4, 4);
            const int32_t topX = 5;
            const int32_t topZ = 5;
            const auto leaf = [&](int32_t x, int32_t y, int32_t z) {
                return is(blocks, topX + x, topY + y, topZ + z, &VanillaBlocks::DARK_OAK_LEAVES);
            };
            for (int32_t x = -2; x <= 3; x++) {
                for (int32_t z = -2; z <= 3; z++) {
                    if ((x == -1 || x == 0) && (z == -1 || z == 0))
                        continue;
                    require(leaf(x, -1, z) || is(blocks, topX + x, topY - 1, topZ + z, &VanillaBlocks::DARK_OAK_LOG),
                            "the ring under the layer is a full 6x6, branches aside");
                }
            }
            require(!leaf(-2, 1, -2) && !leaf(3, 1, 3) && !leaf(-1, 1, -2), "the ring over it drops three per corner");
            require(leaf(0, 1, -2) && leaf(-2, 1, 0), "the ring over it keeps its sides");
            require(leaf(4, 0, 0) && leaf(-3, 0, 0) && leaf(0, 0, 4) && leaf(0, 0, -3),
                    "the layer reaches 3 before and 4 after the top log");
            require(!leaf(-4, 0, 0) && !leaf(5, 0, 0) && !leaf(-3, 0, -3) && !leaf(-3, 0, 4),
                    "the layer stops at the inner radius and drops its corners");
            const bool capped = leaf(0, 2, 0);
            require(leaf(1, 2, 0) == capped && leaf(0, 2, 1) == capped && leaf(1, 2, 1) == capped && !leaf(-1, 2, 0),
                    "the cap is a whole 2x2 from the top log, or nothing");
        }
    }

    void vinesNeedRoom() {
        std::unique_ptr<Level> level = flatLevel();
        BlockManager blocks(*level);
        blocks.setBlockStateAt(4, GROUND + 1, 4, VanillaBlocks::LEAF_LITTER().toBlockState());

        // with vines the tree only replaces air and leaves, so its room check fails on leaf litter
        std::mt19937 vinesRandom(7);
        require(!Tree::place(blocks, ROOFED_WITH_VINES, nullptr, nullptr, &ROOFED, 4, GROUND + 1, 4, vinesRandom, {}),
                "leaf litter blocks the roofed tree with vines");
        std::mt19937 random(7);
        require(Tree::place(blocks, ROOFED_TREE, nullptr, nullptr, &ROOFED, 4, GROUND + 1, 4, random, {}),
                "the plain roofed tree replaces leaf litter");
        require(is(blocks, 4, GROUND + 1, 4, &VanillaBlocks::DARK_OAK_LOG), "the litter gives way to the trunk");
    }
    void plantedSaplings() {
        ServerNetworkHandler owner("Sapling growth", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        NetworkIdentifier id;
        ServerPlayer player(id, 45);
        player.moveToLevel(level);
        player.setGameType(1);
        // the world's spawn is random: no protection for an operator
        player.setOp(true);
        int plot = 0;
        const auto plant = [&](const std::string &wood, int width, int offset = 8) {
            const Vector3i origin(32 * ++plot + offset, 265, 8);
            for (int cx = (origin.x - 12) >> 4; cx <= (origin.x + 12) >> 4; ++cx) {
                for (int cz = -1; cz <= 1; ++cz) {
                    if (!level.isChunkResident(cx, cz))
                        level.insertChunk(LevelChunk(cx, cz)).setPopulated(true);
                }
            }
            for (int dx = -3; dx <= 4; ++dx) {
                for (int dz = -3; dz <= 4; ++dz)
                    level.setBlockState(origin.x + dx, origin.y - 1, origin.z + dz, BlockState("minecraft:dirt"));
            }
            for (int dx = 0; dx < width; ++dx) {
                for (int dz = 0; dz < width; ++dz)
                    level.setBlockState(origin.x + dx, origin.y, origin.z + dz,
                                        BlockState("minecraft:" + wood + "_sapling"));
            }
            return origin;
        };
        const auto meal = [&](const Vector3i &at, ServerPlayer *who) {
            const auto *boneMeal = VanillaItems::fromIdentifier("minecraft:bone_meal");
            require(boneMeal != nullptr, "missing bone meal");
            if (who == nullptr)
                return boneMeal->fertilizeBlock(owner, level, at);
            return boneMeal->onUseOnBlock(owner, *who, owner.createItemStack("minecraft:bone_meal", 1), at, 1, {});
        };

        for (const std::string wood: {"oak", "birch", "spruce", "jungle", "acacia", "cherry", "poplar"}) {
            const auto at = plant(wood, 1);
            require(meal(at, &player), "single sapling rejected bone meal");
            if (level.getBlockState(at.x, at.y, at.z).mName != "minecraft:" + wood + "_log")
                throw std::runtime_error("wrong trunk for single " + wood);
        }
        for (const std::string wood: {"spruce", "jungle", "dark_oak", "pale_oak"}) {
            for (int corner = 0; corner < 4; ++corner) {
                const auto at = plant(wood, 2);
                const Vector3i clicked(at.x + corner % 2, at.y, at.z + corner / 2);
                require(meal(clicked, &player), "square rejected bone meal");
                for (int cell = 0; cell < 4; ++cell) {
                    if (level.getBlockState(at.x + cell % 2, at.y, at.z + cell / 2).mName
                        != "minecraft:" + wood + "_log")
                        throw std::runtime_error("missing trunk for " + wood + " square from corner "
                                                 + std::to_string(corner));
                }
            }
        }
        for (const std::string wood: {"dark_oak", "pale_oak"}) {
            const auto at = plant(wood, 2);
            level.setBlockState(at.x + 1, at.y, at.z + 1, BlockState("minecraft:oak_sapling"));
            require(!meal(at, &player) && !meal(at, nullptr), "mixed square accepted bone meal");
            level.setBlockState(at.x + 1, at.y, at.z + 1, BlockState("minecraft:" + wood + "_sapling"));
            level.setBlockState(at.x, at.y + 1, at.z, BlockState("minecraft:stone"));
            meal(at, &player);
            for (int cell = 0; cell < 4; ++cell)
                require(level.getBlockState(at.x + cell % 2, at.y, at.z + cell / 2).mName
                                == "minecraft:" + wood + "_sapling",
                        "a blocked tree lost a sapling");
        }
        const auto planted = plant("acacia", 1);
        bool sawStage = false;
        for (int attempt = 0; attempt < 128; ++attempt) {
            const auto state = level.getBlockState(planted.x, planted.y, planted.z);
            if (state.mName == "minecraft:acacia_log")
                break;
            sawStage |= state.mStates.getByte("age_bit") != 0;
            require(meal(planted, nullptr), "valid acacia refused ordinary bone meal");
        }
        require(sawStage && level.getBlockState(planted.x, planted.y, planted.z).mName == "minecraft:acacia_log",
                "ordinary bone meal did not advance both growth stages");
        const auto at = plant("dark_oak", 2, 15);
        const auto *sapling = VanillaBlocks::getAs<SaplingBlock>("minecraft:dark_oak_sapling");
        bool aged = false;
        for (int tick = 0; tick < 512; ++tick) {
            const auto state = level.getBlockState(at.x, at.y, at.z);
            if (state.mName == "minecraft:dark_oak_log")
                break;
            aged |= state.mStates.getByte("age_bit") != 0;
            sapling->onRandomTick(owner, level, at, state);
        }
        require(aged && level.getBlockState(at.x + 1, at.y, at.z + 1).mName == "minecraft:dark_oak_log",
                "natural growth did not advance from sapling to a square tree");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    BlockPaletteRegistry::getInstance().initialize();

    int failures = 0;
    const auto check = [&failures](const char *name, const std::function<void()> &run) {
        try {
            run();
            LOG_INFO(LogAreaID::Server, "PASS: %s", name);
        } catch (const std::exception &error) {
            ++failures;
            LOG_ERROR(LogAreaID::Server, "FAIL: %s: %s", name, error.what());
        }
    };

    check("planted saplings", plantedSaplings);
    check("roofed tree trunk", roofedTrunk);
    check("roofed tree canopy", roofedCanopy);
    check("roofed tree with vines needs room", vinesNeedRoom);
    check("jungle bush", jungleBush);
    check("jungle tree hands on its top", jungleTreeHandsOnTop);
    check("mega jungle tree", megaJungle);
    check("savanna tree", savannaTree);
    check("mangrove tree", mangroveTree);
    check("cherry tree", cherryTree);

    BedrockLog::flush();
    return failures == 0 ? 0 : 1;
}

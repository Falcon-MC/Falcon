#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LightSystem.h"

#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    const int32_t X = 8;
    const int32_t Y = 100;
    const int32_t Z = 8;

    const char *const AIR = "minecraft:air";
    const char *const STONE = "minecraft:stone";
    const char *const LEAVES = "minecraft:oak_leaves";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void expectLight(Level &level, int32_t x, int32_t y, int32_t z, int expected, const std::string &name) {
        const int light = level.getSkyLightAt(x, y, z);
        require(light == expected, name + ": " + std::to_string(light) + " instead of " + std::to_string(expected));
    }

    void placeRoof(Level &level, int32_t radius, const char *block) {
        for (int32_t x = X - radius; x <= X + radius; ++x)
            for (int32_t z = Z - radius; z <= Z + radius; ++z)
                level.setBlockState(x, Y, z, BlockState(block));
    }

    void roofsShadeByTheDistanceToTheSky() {
        Level level("sky-light-roof", 4, 1);
        level.insertChunk(LevelChunk(0, 0));
        placeRoof(level, 2, STONE);
        expectLight(level, X, Y + 1, Z, 15, "above the roof");
        expectLight(level, X, Y, Z, 0, "inside the stone");
        expectLight(level, X - 2, Y - 1, Z, 14, "under the edge");
        expectLight(level, X, Y - 1, Z, 12, "under the middle");
        expectLight(level, X, Y - 40, Z, 12, "far under the middle");
        require(LightSystem::brightnessAt(level, Vector3i(X, Y - 1, Z)) > 0.5f, "light 12 is not brighter than a half");

        placeRoof(level, 3, STONE);
        expectLight(level, X, Y - 1, Z, 11, "under a wider roof");
        require(LightSystem::brightnessAt(level, Vector3i(X, Y - 1, Z)) < 0.49f, "spiders stay calm at light 11");

        level.setBlockState(X, Y, Z, BlockState(AIR));
        expectLight(level, X, Y - 1, Z, 15, "under a hole");
        expectLight(level, X - 1, Y - 1, Z, 14, "beside a hole");
        level.setBlockState(X, Y, Z, BlockState(STONE));
        expectLight(level, X, Y - 1, Z, 11, "under the closed hole");

        placeRoof(level, 3, AIR);
        expectLight(level, X, Y - 1, Z, 15, "without a roof");
    }

    void leavesTakeOne() {
        Level level("sky-light-leaves", 4, 1);
        level.insertChunk(LevelChunk(0, 0));
        placeRoof(level, 2, LEAVES);
        expectLight(level, X, Y, Z, 14, "in the leaves");
        expectLight(level, X, Y - 1, Z, 13, "under the leaves");
        expectLight(level, X, Y - 20, Z, 12, "at the foot of the tree");
    }

    // a tunnel open to the west only, from one chunk into the next
    void lightCrossesChunks() {
        Level level("sky-light-border", 4, 1);
        level.insertChunk(LevelChunk(0, 0));
        level.insertChunk(LevelChunk(1, 0));
        for (int32_t x = 14; x <= 20; ++x)
            for (int32_t y = Y - 1; y <= Y + 1; ++y)
                for (int32_t z = Z - 1; z <= Z + 1; ++z)
                    if (x == 20 || y != Y || z != Z)
                        level.setBlockState(x, y, z, BlockState(STONE));

        expectLight(level, 17, Y, Z, 0, "before the chunk of the mouth is lit");
        expectLight(level, 15, Y, Z, 13, "in the chunk of the mouth");
        expectLight(level, 17, Y, Z, 11, "in the next chunk");
        level.setBlockState(14, Y, Z, BlockState(STONE));
        expectLight(level, 17, Y, Z, 0, "with the mouth closed");
        level.setBlockState(14, Y, Z, BlockState(AIR));
        expectLight(level, 19, Y, Z, 9, "at the end of the opened tunnel");
    }

    void changesMatchAFreshLight() {
        const char *const blocks[] = {AIR, STONE, LEAVES, "minecraft:water"};
        Level changed("sky-light-changed", 4, 1);
        Level fresh("sky-light-fresh", 4, 1);
        for (int32_t chunkX = 0; chunkX <= 1; ++chunkX) {
            changed.insertChunk(LevelChunk(chunkX, 0));
            fresh.insertChunk(LevelChunk(chunkX, 0));
        }

        std::mt19937 random(7);
        for (int change = 0; change < 3000; ++change) {
            const int32_t x = 10 + (int32_t) (random() % 12);
            const int32_t y = Y - 6 + (int32_t) (random() % 12);
            const int32_t z = 2 + (int32_t) (random() % 12);
            const BlockState state(blocks[random() % 4]);
            changed.setBlockState(x, y, z, state);
            fresh.setBlockState(x, y, z, state);
            if (change % 25 == 0)
                changed.getSkyLightAt(x, y, z);
        }

        // both chunks lit in both levels first
        for (Level *level: {&changed, &fresh}) {
            level->getSkyLightAt(0, Y, 0);
            level->getSkyLightAt(16, Y, 0);
        }
        for (int32_t x = 0; x < 32; ++x)
            for (int32_t z = 0; z < 16; ++z)
                for (int32_t y = Y - 40; y <= Y + 8; ++y)
                    expectLight(changed, x, y, z, fresh.getSkyLightAt(x, y, z), "after many changes");
    }
}

int main() {
    try {
        roofsShadeByTheDistanceToTheSky();
        leavesTakeOne();
        lightCrossesChunks();
        changesMatchAFreshLight();
    } catch (const std::exception &exception) {
        std::fprintf(stderr, "FAILED: %s\n", exception.what());
        return 1;
    }
    return 0;
}

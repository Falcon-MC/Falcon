#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"

#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    int32_t kelpColumns(const LevelChunk &chunk) {
        int32_t columns = 0;
        for (int32_t x = 0; x < 16; x++) {
            for (int32_t z = 0; z < 16; z++) {
                for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; y++) {
                    if (chunk.getBlock(x, y, z).mName == "minecraft:kelp") {
                        columns++;
                        break;
                    }
                }
            }
        }
        return columns;
    }

    // chunks with every decoration reaching them, as the generation workers make them
    struct DecoratedArea {
        explicit DecoratedArea(int64_t seed)
                : mGenerator(DimensionFactory::createGenerator(DimensionType::Overworld, seed)), mCache(*mGenerator),
                  mSource(seed, DimensionType::Overworld, mCache) {}

        int32_t kelpAt(int32_t chunkX, int32_t chunkZ) {
            std::vector<Tag> blockActors;
            std::vector<Tag> entities;
            return kelpColumns(mSource.generate(chunkX, chunkZ, blockActors, entities));
        }

        std::unique_ptr<ChunkGenerator> mGenerator;
        TerrainCache mCache;
        GeneratorChunkSource mSource;
    };

    // kelp columns of BDS 1.26.70.3 in the world of seed 12345: how many a chunk gets is read from a noise where the
    // last scatter before the kelp rule was placed, which differs from one ocean to another
    void kelpGrowsWhereTheGameGrowsIt() {
        struct Counted {
            int32_t mX;
            int32_t mZ;
            int32_t mColumns;
        };
        static const Counted CHUNKS[] = {{3, 3, 76},      {6, 2, 69},      {1, 1, 0},     {421, 313, 66},
                                         {418, 312, 0},   {79, -612, 76},  {72, -616, 0}, {259, -187, 45},
                                         {257, -192, 0}};
        DecoratedArea area(12345);
        for (const Counted &chunk: CHUNKS) {
            const int32_t found = area.kelpAt(chunk.mX, chunk.mZ);
            require(found == chunk.mColumns, "chunk (" + std::to_string(chunk.mX) + ", " + std::to_string(chunk.mZ)
                                                     + ") has " + std::to_string(found) + " kelp columns instead of "
                                                     + std::to_string(chunk.mColumns));
        }
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    BlockPaletteRegistry::getInstance().initialize();
    BiomeChunkGenDataRegistry::initialize();
    try {
        kelpGrowsWhereTheGameGrowsIt();
    } catch (const std::exception &exception) {
        std::fprintf(stderr, "FAILED: %s\n", exception.what());
        return 1;
    }
    return 0;
}

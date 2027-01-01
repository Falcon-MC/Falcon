#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/TickRecord.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/ChunkGenerator.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"
#include "World/Level/LevelGen/Nether/NetherGenerator.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/LevelGen/Overworld/OverworldGeneratorConstants.h"
#include "World/Level/LevelGen/Overworld/OverworldNoiseHolder.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldAquifer.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldClimate.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
    const int64_t SEED = -1051743253566878335LL;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    uint64_t mix(uint64_t hash, uint64_t value) {
        return hash ^ (value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2));
    }

    void paletteGrowth() {
        PaletteIndices indices;
        indices.assign(SubChunk::BLOCK_COUNT, 0);
        std::vector<uint16_t> expected(SubChunk::BLOCK_COUNT, 0);
        for (uint32_t bits: {1u, 2u, 4u, 8u, 16u}) {
            const uint32_t mask = (1u << bits) - 1;
            indices.set(0, (uint16_t) mask);
            expected[0] = (uint16_t) mask;
            for (size_t i = 0; i < expected.size(); ++i) {
                require(indices[i] == expected[i], "Growing the palette changed a previous block");
                expected[i] = (uint16_t) ((i * 43 + i / 7) & mask);
                indices.set(i, expected[i]);
            }
        }
    }

    void terrainColumnWrites() {
        const BlockState stone("minecraft:stone");
        const BlockState dirt("minecraft:dirt");
        const BlockState air("minecraft:air");
        const std::array<const BlockState *, 8> states = {&air, &stone, &stone, nullptr, &dirt, &dirt, &stone, &air};
        LevelChunk single(0, 0);
        LevelChunk batch(0, 0);
        for (int y: {-64, -56, -8, 0, 8, 13, 312}) {
            single.setBlock(3, y + 3, 5, dirt);
            batch.setBlock(3, y + 3, 5, dirt);
            for (int i = 0; i < 8; ++i) {
                if (states[i] != nullptr)
                    single.setBlock(3, y + i, 5, *states[i]);
            }
            batch.setBlockColumn(3, y, 5, states);
            require(single.encodeNetwork() == batch.encodeNetwork(), "Column writes changed the network palette");
            require(single.getNetworkRevision() == batch.getNetworkRevision(), "Column writes changed the revision");
        }

        std::vector<ChunkWrite> writes;
        batch.setWriteLog(&writes);
        batch.setBlockColumn(1, 0, 0, states);
        batch.setWriteLog(nullptr);
        require(writes.size() == 7 && writes[3].mIndex == (uint32_t) (1 | (4 - LevelChunk::MIN_Y) << 8),
                "Column writes changed the decoration log");
    }

    void aquiferCellTransitions() {
        const OverworldNoiseHolder noise(SEED);
        const OverworldAquiferNoises sources(noise.getNoiseFactory());
        const OverworldClimate climate(noise.getNoiseFactory());
        OverworldAquifer shared(sources, climate, OverworldGeneratorConstants::SEA_LEVEL);
        for (int x: {-12, -11, -10, 4, 5, 6, -11}) {
            for (int z: {4, 5, 6, -12, -11, -10}) {
                for (int y: {-54, -50, -49, -48, -14, -13, -12, -2, -1, 0, 10, 11, 12}) {
                    OverworldAquifer fresh(sources, climate, OverworldGeneratorConstants::SEA_LEVEL);
                    const auto expected = fresh.compute(x, y, z);
                    const auto actual = shared.compute(x, y, z);
                    require(actual.mFluidLevel == expected.mFluidLevel && actual.mLava == expected.mLava
                                    && actual.mDensity == expected.mDensity,
                            "Reusing aquifer candidates changed the fluid or density");
                }
            }
        }
    }

    class EagerOverworld final : public OverworldGenerator {
    public:
        using OverworldGenerator::OverworldGenerator;

        bool canDeferStructureNeighbours() const override {
            return false;
        }
    };

    void structureNeighbours() {
        const OverworldGenerator deferred(SEED);
        const EagerOverworld eager(SEED);
        TerrainCache first(deferred);
        TerrainCache second(eager);
        GeneratorChunkSource a(SEED, DimensionType::Overworld, first);
        GeneratorChunkSource b(SEED, DimensionType::Overworld, second);
        for (int x = -2; x <= 2; ++x) {
            std::vector<Tag> actorsA, actorsB, entitiesA, entitiesB;
            const LevelChunk chunkA = a.generate(x, -1, actorsA, entitiesA);
            const LevelChunk chunkB = b.generate(x, -1, actorsB, entitiesB);
            require(chunkA.encodeNetwork() == chunkB.encodeNetwork() && actorsA == actorsB && entitiesA == entitiesB
                            && chunkA.getStructureBounds().save() == chunkB.getStructureBounds().save()
                            && chunkA.getPendingTicks() == chunkB.getPendingTicks(),
                    "Deferring structure neighbours changed a generated chunk");
        }
        require(first.getTerrainGenerations() < second.getTerrainGenerations(), "Unused neighbours were generated");
    }

    // the water along a chunk's border that stands on something else, and every spring, wait for a tick
    void generatedLiquidsWait() {
        const auto count = [](const ChunkGenerator &generator, DimensionType dimension, int32_t atX, int32_t atZ) {
            TerrainCache cache(generator);
            GeneratorChunkSource source(12345, dimension, cache);
            size_t edges = 0;
            size_t springs = 0;
            for (int32_t chunkX = atX; chunkX < atX + 3; ++chunkX) {
                for (int32_t chunkZ = atZ; chunkZ < atZ + 3; ++chunkZ) {
                    std::vector<Tag> actors, entities;
                    const LevelChunk chunk = source.generate(chunkX, chunkZ, actors, entities);
                    std::vector<BlockTickingQueue::Entry> ticks;
                    int64_t clock = 0;
                    if (!chunk.getPendingTicks().empty())
                        TickRecord::read(chunk.getPendingTicks(), ticks, clock);
                    for (const BlockTickingQueue::Entry &tick: ticks) {
                        require(tick.x >> 4 == chunkX && tick.z >> 4 == chunkZ, "a tick waits in another chunk");
                        const int x = tick.x & 15;
                        const int z = tick.z & 15;
                        const bool water = chunk.getBlock(x, tick.y, z).mName == "minecraft:water";
                        if (water && (x == 0 || x == 15 || z == 0 || z == 15))
                            ++edges;
                        else
                            ++springs;
                    }
                }
            }
            return std::pair{edges, springs};
        };
        const auto overworld = count(OverworldGenerator(12345), DimensionType::Overworld, 212, -60);
        require(overworld.first > 0, "no water along a border waits for a tick");
        require(overworld.second > 0, "no spring waits for a tick");
        const auto nether = count(NetherGenerator(12345), DimensionType::Nether, 0, 0);
        require(nether.first == 0 && nether.second > 0, "no spring of the nether waits for a tick");
    }

    // every block of the area, each chunk with every decoration reaching it
    uint64_t generateArea(int32_t originX, int32_t originZ, int32_t size) {
        const std::unique_ptr<ChunkGenerator> generator = DimensionFactory::createGenerator(DimensionType::Overworld,
                                                                                         SEED);
        TerrainCache cache(*generator);
        GeneratorChunkSource source(SEED, DimensionType::Overworld, cache);
        uint64_t hash = 0;
        for (int32_t chunkZ = originZ; chunkZ < originZ + size; chunkZ++) {
            for (int32_t chunkX = originX; chunkX < originX + size; chunkX++) {
                std::vector<Tag> blockActors;
                std::vector<Tag> entities;
                const LevelChunk chunk = source.generate(chunkX, chunkZ, blockActors, entities);
                for (int x = 0; x < 16; x++) {
                    for (int z = 0; z < 16; z++) {
                        for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; y++) {
                            hash = mix(hash, (uint32_t) chunk.getBlock(x, y, z, 0).getHash());
                            hash = mix(hash, (uint32_t) chunk.getBlock(x, y, z, 1).getHash());
                        }
                    }
                }
            }
        }
        return hash;
    }

    // the per-thread caches of cave sources, structure candidates and mineshaft rolls: an area generated with
    // them cold, on a new thread, and warm from an overlapping area comes out block for block the same
    void cachesKeepTheWorld() {
        uint64_t cold = 0;
        std::thread([&cold]() { cold = generateArea(40, -12, 4); }).join();

        uint64_t warm = 0;
        std::thread([&warm]() {
            generateArea(36, -14, 6);
            warm = generateArea(40, -12, 4);
        }).join();
        require(cold != 0, "the area hashed to nothing");
        require(cold == warm, "the generation caches changed the world");
    }
}

int main() {
    try {
        BlockPaletteRegistry::getInstance().initialize();
        BiomeChunkGenDataRegistry::initialize();
        paletteGrowth();
        terrainColumnWrites();
        aquiferCellTransitions();
        structureNeighbours();
        generatedLiquidsWait();
        cachesKeepTheWorld();
        std::cout << "generation cache checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
    return 0;
}

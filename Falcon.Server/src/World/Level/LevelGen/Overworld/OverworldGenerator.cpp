#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"

#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"

#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/LevelGen/Overworld/Biome/BiomeZoom.h"
#include "World/Level/LevelGen/Overworld/Biome/OverworldBiomeParameters.h"
#include "World/Level/LevelGen/Overworld/Biome/OverworldSpawnSearch.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldFeatureBuilder.h"
#include "World/Level/LevelGen/Structure/AncientCityStructure.h"
#include "World/Level/LevelGen/Structure/BuriedTreasureStructure.h"
#include "World/Level/LevelGen/Structure/DesertPyramidStructure.h"
#include "World/Level/LevelGen/Structure/IglooStructure.h"
#include "World/Level/LevelGen/Structure/JigsawStructures.h"
#include "World/Level/LevelGen/Structure/JungleTempleStructure.h"
#include "World/Level/LevelGen/Structure/MansionStructure.h"
#include "World/Level/LevelGen/Structure/MonumentStructure.h"
#include "World/Level/LevelGen/Structure/MineshaftStructure.h"
#include "World/Level/LevelGen/Structure/OceanRuinStructure.h"
#include "World/Level/LevelGen/Structure/PillagerOutpostStructure.h"
#include "World/Level/LevelGen/Structure/RuinedPortalStructure.h"
#include "World/Level/LevelGen/Structure/ShipwreckStructure.h"
#include "World/Level/LevelGen/Structure/StrongholdStructure.h"
#include "World/Level/LevelGen/Structure/SwampHutStructure.h"
#include "World/Level/LevelGen/Structure/VillageStructure.h"
#include "World/Level/LevelGen/Feature/FeatureNoiseHolder.h"
#include "World/Level/LevelGen/Overworld/Surface/OverworldSurfaceBuilder.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldAquifer.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldCarvers.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldClimate.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldTerrainFiller.h"
#include "World/Level/LevelGen/Overworld/Terrain/TerrainBeard.h"
#include "World/Level/LevelGen/Overworld/Surface/SurfaceOverwriteBuilder.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "Protocol/BlockStateHasher.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <random>
#include <vector>

namespace {
    const BlockState &bedrockState() {
        static const BlockState state = VanillaBlocks::BEDROCK().toBlockState();
        return state;
    }

    // the zoom reads horizontal offsets 0, 8 and 16, vertical search needs the preceding sample for ties
    constexpr int32_t BIOME_SAMPLE_COUNT_XZ = 3;
    constexpr int32_t BIOME_SAMPLE_COUNT_Y =
            ((OverworldGeneratorConstants::MAX_Y + 1 - OverworldGeneratorConstants::MIN_Y) >> 3) + 2;

    float biomeDepth(int32_t y, float offset) {
        return static_cast<float>(static_cast<int16_t>(y)) * -0.0078125f + 1.0f + offset;
    }
}

OverworldGenerator::OverworldGenerator(int64_t seed) : mSeed(seed), mAirHash(BlockStateHasher::hash("minecraft:air")) {
    mNoiseHolder = std::make_unique<OverworldNoiseHolder>(seed);

    mSurfaceOverwriteBuilder = std::make_unique<SurfaceOverwriteBuilder>();

    FeatureNoiseHolder::initialize(mNoiseHolder->getRandomSource());

    mClimate = std::make_unique<OverworldClimate>(mNoiseHolder->getNoiseFactory());
    mTerrainFiller = std::make_unique<OverworldTerrainFiller>(mNoiseHolder->getNoiseFactory(), *mClimate);
    mSurfaceBuilder = std::make_unique<OverworldSurfaceBuilder>(mNoiseHolder->getNoiseFactory(), *mClimate, seed);
    mBiomeParameters = &OverworldBiomeParameters::shared();
    mCarvers = std::make_unique<OverworldCarvers>(seed);
    // the structure sets register their features for /locate as they load
    JigsawStructures::get();
}

OverworldGenerator::~OverworldGenerator() = default;

Vector2i OverworldGenerator::findSpawnColumn() const {
    return OverworldSpawnSearch::find(*mClimate);
}

// climate only, without the zoom: the game's biome search samples the same way
int32_t OverworldGenerator::pickBiome(int32_t x, int32_t y, int32_t z) const {
    const OverworldClimate::Column column = mClimate->sampleColumn(x >> 2, z >> 2);
    const OverworldBiomeParameters::Target target = OverworldBiomeParameters::target(
            column.mTemperature, column.mVegetation, column.mContinentalness, column.mErosion,
            biomeDepth(y, column.mOffset), column.mRidges);
    return BiomeChunkGenDataRegistry::replaceBiome(DimensionType::Overworld, mSeed, x & ~3, z & ~3,
                                                  mBiomeParameters->search(target, nullptr)->mBiome);
}

int32_t OverworldGenerator::getPreliminaryHeight(int32_t x, int32_t z) const {
    int32_t heightMap[256];
    mTerrainFiller->fillPreliminaryHeights(x >> 4, z >> 4, heightMap);
    return heightMap[((x & 15) << 4) | (z & 15)] + 1;
}

std::array<int32_t, 256> OverworldGenerator::getPreliminaryHeights(int32_t chunkX, int32_t chunkZ) const {
    int32_t heightMap[256];
    mTerrainFiller->fillPreliminaryHeights(chunkX, chunkZ, heightMap);

    std::array<int32_t, 256> heights{};
    for (int32_t z = 0; z < 16; ++z) {
        for (int32_t x = 0; x < 16; ++x)
            heights[(size_t) ((z << 4) | x)] = heightMap[(x << 4) | z] + 1;
    }
    return heights;
}

int32_t OverworldGenerator::getPreliminaryLowestHeight(int32_t chunkX, int32_t chunkZ) const {
    int32_t heightMap[256];
    mTerrainFiller->fillPreliminaryHeights(chunkX, chunkZ, heightMap);
    return *std::min_element(std::begin(heightMap), std::end(heightMap)) + 1;
}

int32_t OverworldGenerator::getPreliminarySurfaceLevel(int32_t quartX, int32_t quartZ) const {
    return mClimate->preliminarySurfaceLevel(quartX, quartZ);
}

uint64_t OverworldGenerator::getBiomeCacheId() const {
    return BiomeChunkGenDataRegistry::hasReplacements(DimensionType::Overworld) ? 0 : mClimate->getId();
}

bool OverworldGenerator::canDeferStructureNeighbours() const {
    // a pack surface may contain blocks whose shapes need all neighbours during insertion
    return !BiomeChunkGenDataRegistry::hasPackBiomes();
}

void OverworldGenerator::placeStructures(Level &level, LevelChunk &chunk,
                                         std::vector<GeneratedBlockChange> *overflow) const {
    IglooStructure::place(*this, level, chunk);
    SwampHutStructure::place(*this, level, chunk);
    DesertPyramidStructure::place(*this, level, chunk);
    JungleTempleStructure::place(*this, level, chunk);
    BuriedTreasureStructure::place(*this, level, chunk);
    ShipwreckStructure::place(*this, level, chunk);
    OceanRuinStructure::place(*this, level, chunk);
    PillagerOutpostStructure::place(*this, level, chunk);
    // created after the outpost and the ocean ruins in createGenerator
    RuinedPortalStructure::place(*this, level, chunk);
    VillageStructure::place(*this, level, chunk, overflow);
    // created right after the village in createGenerator
    StrongholdStructure::place(*this, level, chunk);
    MineshaftStructure::place(*this, level, chunk);
    AncientCityStructure::place(*this, level, chunk);
    MansionStructure::place(*this, level, chunk);
    // after the mansion, as in createGenerator: a mansion over the sea keeps its foundation only below the monument
    MonumentStructure::place(*this, level, chunk);
    JigsawStructures::get().place(*this, level, chunk, overflow);
    JigsawStructures::packStructures().place(*this, level, chunk, overflow);
}

bool OverworldGenerator::isInStructure(int32_t x, int32_t y, int32_t z) const {
    return MineshaftStructure::contains(*this, x, y, z) || StrongholdStructure::contains(*this, x, y, z)
           || AncientCityStructure::contains(*this, x, y, z) || JigsawStructures::get().contains(*this, x, y, z)
           || JigsawStructures::packStructures().contains(*this, x, y, z);
}

void OverworldGenerator::decorate(Level &level, LevelChunk &chunk, std::vector<GeneratedBlockChange> *overflow) const {
    OverworldFeatureBuilder::apply(level, chunk, *mClimate, overflow);
}

int64_t OverworldGenerator::parseSeed(const std::string &value) {
    if (value.empty())
        return 0;

    char *end = nullptr;
    const long long parsed = std::strtoll(value.c_str(), &end, 10);
    if (end != nullptr && *end == '\0')
        return (int64_t) parsed;

    // Non-numeric seeds are reduced to a 32-bit seed with the 31-multiplier string hash.
    int32_t hash = 0;
    for (char character: value)
        hash = (int32_t) ((uint32_t) hash * 31u + (uint32_t) (unsigned char) character);

    return (int64_t) hash;
}

void OverworldGenerator::_generateTerrain(LevelChunk &chunk, int32_t *heightMap, std::mt19937 &random,
                                          OverworldAquifer &aquifer) const {
    const int32_t minY = OverworldGeneratorConstants::MIN_Y;
    // jigsaw pieces and buried strongholds near the chunk; the preliminary heights leave it out
    TerrainBeard beard;
    VillageStructure::addBeard(*this, chunk.getX(), chunk.getZ(), beard);
    JigsawStructures::get().addBeard(*this, chunk.getX(), chunk.getZ(), beard);
    JigsawStructures::packStructures().addBeard(*this, chunk.getX(), chunk.getZ(), beard);
    StrongholdStructure::addBeard(*this, chunk.getX(), chunk.getZ(), beard);
    AncientCityStructure::addBeard(*this, chunk.getX(), chunk.getZ(), beard);
    mTerrainFiller->fill(chunk, heightMap, aquifer, &beard);

    // the first draws of the chunk's random lay 2 to 5 bedrock layers over whatever the noise placed
    for (int32_t x = 0; x < 16; x++) {
        for (int32_t z = 0; z < 16; z++) {
            const int32_t layers = (int32_t) (random() % 4u) + 2;
            for (int32_t i = 0; i < layers; i++)
                chunk.setBlock(x, minY + i, z, bedrockState());
        }
    }
}

void OverworldGenerator::_generateBiomeMap(LevelChunk &chunk) const {
    const int32_t originX = chunk.getX() << 4;
    const int32_t originY = OverworldGeneratorConstants::MIN_Y - 8;
    const int32_t originZ = chunk.getZ() << 4;

    // per worker: fully rewritten each chunk, the buffer only saves the allocation
    thread_local std::vector<int32_t> samples;
    samples.resize((size_t) (BIOME_SAMPLE_COUNT_XZ * BIOME_SAMPLE_COUNT_XZ * BIOME_SAMPLE_COUNT_Y));
    const bool hasReplacements = BiomeChunkGenDataRegistry::hasReplacements(DimensionType::Overworld);
    size_t index = 0;
    for (int32_t indexX = 0; indexX < BIOME_SAMPLE_COUNT_XZ; indexX++) {
        const int32_t x = originX + 8 * indexX;
        for (int32_t indexZ = 0; indexZ < BIOME_SAMPLE_COUNT_XZ; indexZ++) {
            const int32_t z = originZ + 8 * indexZ;
            const OverworldClimate::Column column = mClimate->sampleColumn(x >> 2, z >> 2);
            const auto choices = mBiomeParameters->column(OverworldBiomeParameters::target(
                    column.mTemperature, column.mVegetation, column.mContinentalness, column.mErosion, 0.0f,
                    column.mRidges));
            const OverworldBiomeParameters::Node *last = nullptr;
            int32_t original = -1;
            int32_t replacement = -1;
            for (int32_t indexY = 0; indexY < BIOME_SAMPLE_COUNT_Y; indexY++) {
                const int32_t y = originY + 8 * indexY;
                const OverworldBiomeParameters::Target target = OverworldBiomeParameters::target(
                        column.mTemperature, column.mVegetation, column.mContinentalness, column.mErosion,
                        biomeDepth(y, column.mOffset), column.mRidges);
                last = mBiomeParameters->searchColumn(choices, target, last);
                if (hasReplacements) {
                    if (original != last->mBiome) {
                        original = last->mBiome;
                        replacement = BiomeChunkGenDataRegistry::replaceBiome(DimensionType::Overworld, mSeed, x, z,
                                                                             original);
                    }
                    samples[index++] = replacement;
                } else {
                    samples[index++] = last->mBiome;
                }
            }
        }
    }

    // the zoom takes the level's 32-bit seed
    BiomeZoom zoom((uint32_t) mSeed, originX, originY, originZ, BIOME_SAMPLE_COUNT_XZ, BIOME_SAMPLE_COUNT_Y,
                   BIOME_SAMPLE_COUNT_XZ);
    const auto uniformSamples = [&](int32_t startX, int32_t startY, int32_t startZ, int32_t size)
            -> std::optional<int32_t> {
        const int32_t first = samples[(size_t) zoom.sampleIndex(startX, startY, startZ)];
        for (int32_t x = startX; x < startX + size; ++x) {
            for (int32_t z = startZ; z < startZ + size; ++z) {
                for (int32_t y = startY; y < startY + size; ++y) {
                    if (samples[(size_t) zoom.sampleIndex(x, y, z)] != first)
                        return std::nullopt;
                }
            }
        }
        return first;
    };

    for (int32_t section = 0; section < LevelChunk::SUB_CHUNK_COUNT; ++section) {
        const int32_t sectionY = LevelChunk::MIN_Y + section * 16;
        const int32_t sampleY = 2 * section + 1;
        if (const auto biome = uniformSamples(0, sampleY, 0, 3)) {
            chunk.fillSubChunkBiome(section, (uint32_t) *biome);
            continue;
        }

        // inside one eight-block cell, the eight possible samples stay the same
        std::array<std::optional<int32_t>, 8> uniformCells;
        for (int32_t x = 0; x < 2; ++x) {
            for (int32_t z = 0; z < 2; ++z) {
                for (int32_t y = 0; y < 2; ++y)
                    uniformCells[(size_t) (x * 4 + z * 2 + y)] = uniformSamples(x, sampleY + y, z, 2);
            }
        }

        std::array<uint32_t, SubChunk::BLOCK_COUNT> biomes;
        size_t next = 0;
        const int32_t chunkX = chunk.getX() << 4;
        const int32_t chunkZ = chunk.getZ() << 4;
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z) {
                const int32_t cell = (x >> 3) * 4 + (z >> 3) * 2;
                for (int32_t half = 0; half < 2; ++half) {
                    const int32_t baseY = sectionY + half * 8;
                    const auto &biome = uniformCells[(size_t) (cell + half)];
                    if (biome) {
                        for (int32_t y = 0; y < 8; ++y)
                            biomes[next++] = (uint32_t) *biome;
                        continue;
                    }
                    const auto nearest = zoom.nearestSamples(chunkX + x, baseY, chunkZ + z);
                    for (int32_t y = 0; y < 8; ++y)
                        biomes[next++] = (uint32_t) samples[(size_t) nearest[y]];
                }
            }
        }
        chunk.setGeneratedBiomes(section, biomes);
    }
}

void OverworldGenerator::generate(LevelChunk &chunk) const {
    int32_t heightMap[256];
    for (int32_t i = 0; i < 256; i++)
        heightMap[i] = 0;

    // the chunk's random, shared by the bedrock floor and the surface
    std::mt19937 random(132899541u * (uint32_t) chunk.getZ() + 341872712u * (uint32_t) chunk.getX());
    OverworldAquifer aquifer = mTerrainFiller->createAquifer();
    // The fill records an upper bound for every column only if no earlier blocks can be above it.
    const LevelChunk &initial = chunk;
    bool empty = true;
    for (int section = LevelChunk::SUB_CHUNK_COUNT - 1; section >= 0; --section) {
        if (!initial.getSubChunk(section).isEmpty()) {
            empty = false;
            break;
        }
    }
    _generateTerrain(chunk, heightMap, random, aquifer);

    for (int32_t x = 0; x < 16; x++) {
        for (int32_t z = 0; z < 16; z++)
            chunk.setHeight(x, z, heightMap[(x << 4) | z]);
    }

    _generateBiomeMap(chunk);

    mSurfaceBuilder->apply(chunk, random, empty ? heightMap : nullptr);

    mSurfaceOverwriteBuilder->apply(chunk);

    mCarvers->carve(chunk, aquifer);

    // carvers can open a column from the top
    for (int32_t x = 0; x < 16; x++) {
        for (int32_t z = 0; z < 16; z++) {
            int32_t y = chunk.getHeight(x, z);
            while (y >= OverworldGeneratorConstants::MIN_Y && chunk.getBlock(x, y, z).getHash() == mAirHash)
                y--;
            chunk.setHeight(x, z, y);
        }
    }

    chunk.clearDirty();
}

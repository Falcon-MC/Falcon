#pragma once

#include "Core/Math/Vector3i.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Chunk/GeneratedBlockChange.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

class Level;
class LevelChunk;

class ChunkGenerator {
public:
    virtual ~ChunkGenerator() = default;

    virtual DimensionType getDimensionType() const = 0;

    virtual void generate(LevelChunk &chunk) const = 0;

    // false when the terrain could not be made: the chunk is to be dropped or left unpopulated, and asked for again
    virtual bool tryGenerate(LevelChunk &chunk) const {
        generate(chunk);
        return true;
    }

    // tryGenerate can be false: an unpopulated chunk then holds no terrain
    virtual bool canFail() const {
        return false;
    }

    virtual bool hasDecoration() const {
        return true;
    }

    // the structure pieces in the chunk, before any feature reaches it: the game post processes the structures
    // of a chunk once its 3x3 has terrain, and decorates a chunk only once its whole 3x3 holds them
    virtual void placeStructures(Level &, LevelChunk &, std::vector<GeneratedBlockChange> *) const {}

    // opt in only for structures reading neighbours through the scratch level's block and chunk lookups
    virtual bool canDeferStructureNeighbours() const {
        return false;
    }

    // true when the whole box of a structure holds the block, between its pieces too
    virtual bool isInStructure(int32_t, int32_t, int32_t) const {
        return false;
    }

    // the features, on terrain already holding the structures of the chunk and its neighbours
    virtual void decorate(Level &level, LevelChunk &chunk, std::vector<GeneratedBlockChange> *overflow) const = 0;

    virtual int64_t getSeed() const = 0;

    virtual int getSpawnY() const = 0;

    // the column a new world starts at, z as y
    virtual Vector2i findSpawnColumn() const {
        return Vector2i(0, 0);
    }

    virtual int32_t getAirHash() const = 0;

    // A nonzero id identifies stable biome and preliminary height results for this generator.
    virtual uint64_t getBiomeCacheId() const {
        return 0;
    }

    virtual int32_t pickBiome(int32_t x, int32_t y, int32_t z) const = 0;

    // y above the top solid or liquid block from terrain generation alone: what the game reads for an unloaded
    // column; generates a throwaway chunk: any thread, but not cheap
    virtual int32_t getPreliminaryHeight(int32_t x, int32_t z) const;

    // y above the top solid block of the generated column, carvers included and liquids skipped: where the game
    // lays a structure on the ground; generates a throwaway chunk
    int32_t getGeneratedSolidHeight(int32_t x, int32_t z) const;

    // a throwaway chunk of terrain, for reading many columns of the same chunk
    std::unique_ptr<LevelChunk> generateTerrain(int32_t chunkX, int32_t chunkZ) const;

    // getGeneratedSolidHeight for a chunk the caller already holds
    static int32_t solidHeight(const LevelChunk &chunk, int32_t localX, int32_t localZ);

    // the coarse height structures read their biomes at: the terrain density alone, with no water and cut to the
    // eight block noise cells, so a sea column reports its floor
    virtual int32_t getPreliminarySurfaceLevel(int32_t quartX, int32_t quartZ) const;

    // getPreliminaryHeight of every column of a chunk, z major, from a single throwaway chunk
    virtual std::array<int32_t, 256> getPreliminaryHeights(int32_t chunkX, int32_t chunkZ) const;

    // the lowest getPreliminaryHeight of the chunk's columns, from a single throwaway chunk
    virtual int32_t getPreliminaryLowestHeight(int32_t chunkX, int32_t chunkZ) const;
};

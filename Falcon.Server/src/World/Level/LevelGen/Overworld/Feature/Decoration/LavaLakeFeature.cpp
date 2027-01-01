#include "World/Level/LevelGen/Overworld/Feature/Decoration/LavaLakeFeature.h"

#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/FeatureRandom.h"

#include <array>

namespace {
    using DecorationSupport::isSolid;
    using FeatureRandom::nextFloat;
    using FeatureRandom::nextInt;

    constexpr int32_t SIDE = 16;
    constexpr int32_t HEIGHT = 8;
    // lava below, air from here up
    constexpr int32_t SURFACE = 4;

    class Shape {
    public:
        explicit Shape(std::mt19937 &random) {
            for (int32_t count = nextInt(random, 4) + 4; count > 0; count--)
                _dig(random);
        }

        bool holds(int32_t x, int32_t y, int32_t z) const {
            return x >= 0 && x < SIDE && z >= 0 && z < SIDE && y >= 0 && y < HEIGHT && mInside[_index(x, y, z)];
        }

        // out of the lake, against it
        bool isBorder(int32_t x, int32_t y, int32_t z) const {
            return !holds(x, y, z)
                   && (holds(x + 1, y, z) || holds(x - 1, y, z) || holds(x, y, z + 1) || holds(x, y, z - 1)
                       || holds(x, y + 1, z) || holds(x, y - 1, z));
        }

    private:
        static size_t _index(int32_t x, int32_t y, int32_t z) {
            return static_cast<size_t>((x * SIDE + z) * HEIGHT + y);
        }

        void _dig(std::mt19937 &random) {
            const float sizeX = nextFloat(random) * 6.0f + 3.0f;
            const float sizeY = nextFloat(random) * 4.0f + 2.0f;
            const float sizeZ = nextFloat(random) * 6.0f + 3.0f;
            const float centerX = (16.0f - sizeX - 2.0f) * nextFloat(random) + 1.0f + sizeX * 0.5f;
            const float centerY = (8.0f - sizeY - 4.0f) * nextFloat(random) + 2.0f + sizeY * 0.5f;
            const float centerZ = (16.0f - sizeZ - 2.0f) * nextFloat(random) + 1.0f + sizeZ * 0.5f;
            for (int32_t x = 1; x < SIDE - 1; x++) {
                for (int32_t z = 1; z < SIDE - 1; z++) {
                    for (int32_t y = 1; y < HEIGHT - 1; y++) {
                        const float awayX = (static_cast<float>(x) - centerX) / (sizeX * 0.5f);
                        const float awayY = (static_cast<float>(y) - centerY) / (sizeY * 0.5f);
                        const float awayZ = (static_cast<float>(z) - centerZ) / (sizeZ * 0.5f);
                        if (awayY * awayY + awayX * awayX + awayZ * awayZ < 1.0f)
                            mInside[_index(x, y, z)] = true;
                    }
                }
            }
        }

        std::array<bool, SIDE * SIDE * HEIGHT> mInside{};
    };

    template <typename Visit>
    void forEachCell(Visit visit) {
        for (int32_t x = 0; x < SIDE; x++) {
            for (int32_t z = 0; z < SIDE; z++) {
                for (int32_t y = 0; y < HEIGHT; y++)
                    visit(x, y, z);
            }
        }
    }
}

bool LavaLakeFeature::place(BlockManager &blocks, int32_t x, int32_t y, int32_t z, std::mt19937 &random) {
    if (y <= LevelChunk::MIN_Y + 4)
        return false;

    const int32_t originX = x - 8;
    const int32_t originZ = z - 8;
    while (y > 0 && DecorationSupport::isAir(blocks.getBlockAt(originX, y, originZ)))
        y--;
    const int32_t originY = y - 4;

    const Shape shape(random);
    static const BlockState lava = VanillaBlocks::LAVA().toBlockState();
    static const BlockState stone = VanillaBlocks::STONE().toBlockState();
    static const BlockState grass = VanillaBlocks::GRASS_BLOCK().toBlockState();

    // no liquid beside the hollow part, nothing the lava would run into
    bool closed = true;
    forEachCell([&](int32_t cellX, int32_t cellY, int32_t cellZ) {
        if (!closed || !shape.isBorder(cellX, cellY, cellZ))
            return;

        const BlockState &state = blocks.getBlockAt(originX + cellX, originY + cellY, originZ + cellZ);
        closed = cellY >= SURFACE ? !DecorationSupport::isLiquid(state) : isSolid(state) || state.mName == lava.mName;
    });
    if (!closed)
        return false;

    forEachCell([&](int32_t cellX, int32_t cellY, int32_t cellZ) {
        if (shape.holds(cellX, cellY, cellZ))
            blocks.setBlockStateAt(originX + cellX, originY + cellY, originZ + cellZ,
                                   cellY < SURFACE ? lava : DecorationSupport::airState());
    });

    const auto isDirt = [](const BlockState &state) {
        return state.mName == VanillaBlocks::DIRT().getIdentifier()
               || state.mName == VanillaBlocks::COARSE_DIRT().getIdentifier();
    };
    // the dirt the hollow part lays bare to the sky
    const auto seesSky = [&](int32_t blockX, int32_t blockY, int32_t blockZ) {
        for (int32_t above = blockY; above < originY + HEIGHT; above++) {
            if (!DecorationSupport::isAir(blocks.getBlockAt(blockX, above, blockZ)))
                return false;
        }
        return blocks.getHeightAt(blockX, blockZ) < originY + HEIGHT;
    };
    forEachCell([&](int32_t cellX, int32_t cellY, int32_t cellZ) {
        if (cellY < SURFACE || !shape.holds(cellX, cellY, cellZ))
            return;

        const int32_t blockX = originX + cellX;
        const int32_t blockY = originY + cellY;
        const int32_t blockZ = originZ + cellZ;
        if (isDirt(blocks.getBlockAt(blockX, blockY - 1, blockZ)) && seesSky(blockX, blockY, blockZ))
            blocks.setBlockStateAt(blockX, blockY - 1, blockZ, grass);
    });

    forEachCell([&](int32_t cellX, int32_t cellY, int32_t cellZ) {
        if (!shape.isBorder(cellX, cellY, cellZ) || (cellY >= SURFACE && nextInt(random, 2) == 0))
            return;

        const int32_t blockX = originX + cellX;
        const int32_t blockY = originY + cellY;
        const int32_t blockZ = originZ + cellZ;
        if (isSolid(blocks.getBlockAt(blockX, blockY, blockZ)))
            blocks.setBlockStateAt(blockX, blockY, blockZ, stone);
    });
    return true;
}

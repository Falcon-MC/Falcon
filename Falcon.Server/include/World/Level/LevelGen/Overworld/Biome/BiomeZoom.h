#pragma once

#include <array>
#include <cstdint>
#include <vector>

// spreads biomes sampled every 8 blocks to single blocks through jittered nearest samples
class BiomeZoom {
public:
    // samples cover countX * countZ * countY points 8 blocks apart from origin, y varying fastest
    BiomeZoom(uint32_t seed, int32_t originX, int32_t originY, int32_t originZ, int32_t countX, int32_t countY,
              int32_t countZ);

    // one vertical cell, starting at an eight-block boundary
    std::array<int32_t, 8> nearestSamples(int32_t x, int32_t y, int32_t z);

    int32_t sampleIndex(int32_t indexX, int32_t indexY, int32_t indexZ) const {
        return (indexX * mCountZ + indexZ) * mCountY + indexY;
    }

private:
    struct Jitter {
        float mX;
        float mY;
        float mZ;
    };

    using Four = float __attribute__((vector_size(16)));

    // The chunk walks along z, alternating the lower and upper halves of a section.
    struct Row {
        int32_t mX = 0;
        int32_t mBase = -1;
        Four mDistanceXY[8][2]{};
        float mOffsetZ[8]{};
        int32_t mIndex[8]{};
    };

    Row mRows[2];
    int32_t mOriginX;
    int32_t mOriginY;
    int32_t mOriginZ;
    int32_t mCountY;
    int32_t mCountZ;
    std::vector<Jitter> mJitter;
};
